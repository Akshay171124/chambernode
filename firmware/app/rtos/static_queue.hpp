#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "FreeRTOS.h"
#include "app/ports.hpp"
#include "queue.h"
#include "task.h"

namespace cn {

// Fixed-capacity FreeRTOS queue with its storage inside the object (static
// allocation, no heap). Firmware only (not in the host build). Items are
// copied by memcpy, so T must be trivially copyable.
//
// N == 1 is a mailbox: post() overwrites the single slot (xQueueOverwrite), so
// it always succeeds and peek() returns the latest value. For N > 1 post()
// does not wait and returns false when the queue is full. The queue does not
// count refused posts: the owning core counts them (droppedPosts()).
//
// Create it as a static or global object; the constructor calls
// xQueueCreateStatic, which is fine before the scheduler starts. The object
// must not move or be copied (FreeRTOS holds pointers into it).
template <class T, size_t N>
class StaticQueue : public Sink<T>, public MailboxReader<T> {
  static_assert(N >= 1, "queue needs at least one slot");
  static_assert(std::is_trivially_copyable<T>::value, "queue items are memcpy'd");

 public:
  StaticQueue() : handle_(xQueueCreateStatic(N, sizeof(T), storage_, &control_)) {}
  StaticQueue(const StaticQueue&) = delete;
  StaticQueue& operator=(const StaticQueue&) = delete;

  // Also wake `task` (xTaskNotifyGive) after every successful post. Call it
  // before any post happens. Task context only, not from an ISR.
  void setNotifyOnPost(TaskHandle_t task) { notify_ = task; }

  // Task context only: it uses the non-FromISR queue and notify calls. An ISR
  // producer uses an SpscRing plus a FromISR notify (as the UART RX does).
  [[nodiscard]] bool post(const T& v) override {
    configASSERT(!portCHECK_IF_IN_ISR());
    BaseType_t ok;
    if constexpr (N == 1) {
      ok = xQueueOverwrite(handle_, &v);
    } else {
      ok = xQueueSend(handle_, &v, 0);
    }
    if (ok != pdTRUE) return false;
    if (notify_ != nullptr) (void)xTaskNotifyGive(notify_);
    return true;
  }

  // Waits up to `ticks` for an item and removes it.
  [[nodiscard]] bool receive(T& out, TickType_t ticks) {
    return xQueueReceive(handle_, &out, ticks) == pdTRUE;
  }

  // Copies the oldest item without removing it; false if empty.
  bool peek(T& out) const override { return xQueuePeek(handle_, &out, 0) == pdTRUE; }

 private:
  uint8_t storage_[N * sizeof(T)] = {};
  StaticQueue_t control_ = {};
  QueueHandle_t handle_;
  TaskHandle_t notify_ = nullptr;
};

}  // namespace cn
