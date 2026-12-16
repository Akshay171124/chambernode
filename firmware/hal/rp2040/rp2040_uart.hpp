#pragma once

#include <cstddef>
#include <cstdint>

#include "hal/serial_port.hpp"
#include "util/spsc_ring.hpp"

namespace cn {

// UART0 at 115200 8N1. The UART0 RX interrupt moves received bytes from the
// 32-byte hardware FIFO into a 512-byte ring, so bytes that arrive while the
// main loop is busy (a host retry during a sector erase, say) are kept
// instead of overflowing the FIFO. Only one instance may exist: the interrupt
// handler is a plain function.
class Rp2040Uart : public SerialPort {
 public:
  static constexpr uint32_t kBaud = 115200;
  static constexpr size_t kRxRingSize = 512;

  Rp2040Uart(uint8_t txPin, uint8_t rxPin) : txPin_(txPin), rxPin_(rxPin) {}

  // UART0 on, then its pins, then the RX interrupt.
  void init();

  // Blocks until every byte is in the TX FIFO (uart_write_blocking), so it
  // always returns data.size.
  size_t write(ByteSpan data) override;
  // Non-blocking: pops what the interrupt has buffered.
  size_t read(MutableByteSpan out) override;

 private:
  static void onRxInterrupt();

  uint8_t txPin_;
  uint8_t rxPin_;
  SpscRing<kRxRingSize> rx_;  // producer: onRxInterrupt; consumer: read()
};

}  // namespace cn
