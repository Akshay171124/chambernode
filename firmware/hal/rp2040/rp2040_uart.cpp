#include "hal/rp2040/rp2040_uart.hpp"

#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/uart.h"

namespace cn {

namespace {
// Set once in init(), before the interrupt is enabled.
Rp2040Uart* gInstance = nullptr;
}  // namespace

void Rp2040Uart::init() {
  // The pads come out of reset with the pull-down on, so GP0 already sits
  // weakly low from reset until this point; only a pull-up on the board can
  // avoid that. Routing the pins after uart_init() hands TX to a UART that
  // already idles high, so the routing itself adds no extra low glitch.
  uart_init(uart0, kBaud);
  uart_set_format(uart0, 8, 1, UART_PARITY_NONE);
  gpio_set_function(txPin_, GPIO_FUNC_UART);
  gpio_set_function(rxPin_, GPIO_FUNC_UART);

  gInstance = this;
  irq_set_exclusive_handler(UART0_IRQ, &Rp2040Uart::onRxInterrupt);
  irq_set_enabled(UART0_IRQ, true);
  // RX interrupt at 4 bytes in the FIFO, plus the RX timeout interrupt after
  // 32 bit periods of silence, so a short frame's tail is not left behind.
  uart_set_irqs_enabled(uart0, /*rx_has_data=*/true, /*tx_needs_data=*/false);
}

void Rp2040Uart::onRxInterrupt() {
  // Empty the FIFO completely: that clears both interrupt sources. A full
  // ring drops the byte and counts it; the frame parser then rejects the
  // damaged frame (COBS or CRC check) and the host retries.
  while (uart_is_readable(uart0)) {
    (void)gInstance->rx_.push(static_cast<uint8_t>(uart_getc(uart0)));
  }
}

size_t Rp2040Uart::write(ByteSpan data) {
  uart_write_blocking(uart0, data.data, data.size);
  return data.size;
}

size_t Rp2040Uart::read(MutableByteSpan out) {
  size_t n = 0;
  while (n < out.size && rx_.pop(out[n])) ++n;
  return n;
}

}  // namespace cn
