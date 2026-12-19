#pragma once

#include <cstddef>
#include <cstdint>

#include "hal/serial_port.hpp"
#include "util/spsc_ring.hpp"

namespace cn {

// UART0 at 115200 8N1, interrupt-driven in both directions. One ISR
// (UART0_IRQ) serves both:
//  - RX: moves received bytes from the 32-byte hardware FIFO into a 512-byte
//    ring, so bytes that arrive while the application is busy (a host retry
//    during a sector erase, say) are kept instead of overflowing the FIFO.
//  - TX: refills the hardware FIFO from a 1024-byte ring and switches the TX
//    interrupt off when the ring is empty.
// Only one instance may exist: the interrupt handler is a plain function.
class Rp2040Uart : public SerialPort {
 public:
  static constexpr uint32_t kBaud = 115200;
  static constexpr size_t kRxRingSize = 512;
  static constexpr size_t kTxRingSize = 1024;
  static constexpr uint8_t kNoPin = 0xFF;

  Rp2040Uart(uint8_t txPin, uint8_t rxPin) : txPin_(txPin), rxPin_(rxPin) {}

  // UART0 on, then its pins, then the RX interrupt.
  void init();

  // Called from the ISR after it has drained received bytes from the RX FIFO
  // (not on a TX-only interrupt). It runs in interrupt context, so it must be
  // ISR-safe: no blocking, only *FromISR RTOS calls (Task 7 uses
  // vTaskNotifyGiveFromISR followed by portYIELD_FROM_ISR). Set it before
  // init(); nullptr = no hook.
  void setRxNotify(void (*fn)()) { rxNotify_ = fn; }

  // While the ISR runs, drive this GPIO high (set on entry, clear on exit) via
  // sio_hw->gpio_set/clr, like the context-switch trace. kNoPin (0xFF) = none.
  // The caller configures the pin as an SIO output. Set it before init().
  // A pin of 30 or more (there is no such GPIO) means none.
  void setIsrTracePin(uint8_t pin) { isrTracePin_ = pin < 30 ? pin : kNoPin; }

  // Non-blocking (never waits, never yields). Copies what fits into the TX
  // ring, enables the TX interrupt, and returns the number of bytes accepted.
  // That is 0 when the ring is full and may be less than data.size, so the
  // caller must send the remainder later (a short write never truncates a
  // frame if the caller loops). Single producer: only one task may call it.
  size_t write(ByteSpan data) override;
  // Non-blocking: pops what the interrupt has buffered.
  size_t read(MutableByteSpan out) override;

 private:
  static void onInterrupt();

  uint8_t txPin_;
  uint8_t rxPin_;
  void (*rxNotify_)() = nullptr;
  uint8_t isrTracePin_ = kNoPin;
  SpscRing<kRxRingSize> rx_;  // producer: ISR; consumer: read()
  SpscRing<kTxRingSize> tx_;  // producer: write(); consumer: ISR
};

}  // namespace cn
