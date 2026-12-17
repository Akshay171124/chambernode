#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace cn {

// Lock-free single-producer / single-consumer byte ring (e.g. UART RX ISR ->
// main loop). Exactly one thread/ISR may call push(), exactly one may call
// pop(). head and tail are free-running counters; the slot is index & (N-1),
// so full is head - tail == N and no slot is wasted. Unsigned wrap-around
// keeps the subtraction correct.
//
// Ordering: the producer writes the byte, then publishes it with a release
// store of head; the consumer's acquire load of head guarantees it sees the
// byte. Symmetrically the consumer releases tail after copying the byte out,
// and the producer acquires tail before overwriting that slot.
template <size_t N>
class SpscRing {
  static_assert(N != 0 && (N & (N - 1)) == 0, "N must be a power of two");

 public:
  // Producer side. Returns false (and counts a drop) if full.
  bool push(uint8_t v) {
    const uint32_t h = head_.load(std::memory_order_relaxed);
    const uint32_t t = tail_.load(std::memory_order_acquire);
    if (h - t == N) {
      // Single writer (the producer): plain load+store stays lock-free on
      // Cortex-M0+, where fetch_add would need an atomic library call.
      dropped_.store(dropped_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
      return false;
    }
    buf_[h & kMask] = v;
    head_.store(h + 1, std::memory_order_release);
    return true;
  }

  // Consumer side. Returns false if empty.
  bool pop(uint8_t& out) {
    const uint32_t t = tail_.load(std::memory_order_relaxed);
    const uint32_t h = head_.load(std::memory_order_acquire);
    if (h == t) return false;
    out = buf_[t & kMask];
    tail_.store(t + 1, std::memory_order_release);
    return true;
  }

  size_t size() const {
    const uint32_t t = tail_.load(std::memory_order_acquire);
    const uint32_t h = head_.load(std::memory_order_acquire);
    return static_cast<size_t>(h - t);
  }

  uint32_t dropped() const { return dropped_.load(std::memory_order_relaxed); }

  // TEST ONLY: sets both counters to `value` (ring stays empty) so a test can
  // start just below 2^32 and cross the wrap. Not thread-safe; call it before
  // any push/pop. Production code must never call it.
  void seedIndicesForTest(uint32_t value) {
    head_.store(value, std::memory_order_relaxed);
    tail_.store(value, std::memory_order_relaxed);
  }

 private:
  static constexpr uint32_t kMask = static_cast<uint32_t>(N - 1);
  uint8_t buf_[N] = {};
  std::atomic<uint32_t> head_{0};
  std::atomic<uint32_t> tail_{0};
  std::atomic<uint32_t> dropped_{0};
};

}  // namespace cn
