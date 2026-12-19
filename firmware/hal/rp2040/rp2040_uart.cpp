#include "hal/rp2040/rp2040_uart.hpp"

#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/structs/sio.h"
#include "hardware/uart.h"

#include <atomic>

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
  irq_set_exclusive_handler(UART0_IRQ, &Rp2040Uart::onInterrupt);
  irq_set_enabled(UART0_IRQ, true);
  // RX interrupt at 4 bytes in the FIFO, plus the RX timeout interrupt after
  // 32 bit periods of silence, so a short frame's tail is not left behind.
  uart_set_irqs_enabled(uart0, /*rx_has_data=*/true, /*tx_needs_data=*/false);
}

void Rp2040Uart::onInterrupt() {
  Rp2040Uart& u = *gInstance;
  if (u.isrTracePin_ != kNoPin) sio_hw->gpio_set = 1u << u.isrTracePin_;

  // RX: empty the FIFO completely: that clears both RX interrupt sources. A
  // full ring drops the byte and counts it; the frame parser then rejects the
  // damaged frame (COBS or CRC check) and the host retries.
  bool gotRx = false;
  while (uart_is_readable(uart0)) {
    (void)u.rx_.push(static_cast<uint8_t>(uart_getc(uart0)));
    gotRx = true;
  }

  // TX: refill the FIFO from the ring until the FIFO is full or the ring is
  // empty. Then, if the ring is empty, mask the TX interrupt (the raw
  // TX status stays latched, so it would keep re-entering the ISR). write()
  // pends this IRQ itself, because enabling TXIM on an idle UART does not
  // raise it. Ordering against write():
  //   producer: (1) push bytes into tx_ (release store of head)
  //             (2) set TXIM
  //   ISR:      (a) drain tx_ -> FIFO, ring seen empty
  //             (b) clear TXIM
  //             (c) full fence, then look at tx_ again
  //             (d) if it is no longer empty, set TXIM again
  // If (1) lands before (c), the ISR sees the bytes at (c) and re-enables at
  // (d). If (1) lands after (c), then (2) is after (b) as well (the producer
  // can only run after the ISR returns, and (2) follows (1)), so the producer's
  // set TXIM is the last write and leaves the interrupt enabled. Either way a
  // byte is never stranded in the ring with the interrupt off. A spurious
  // extra interrupt is harmless: it finds the ring empty and masks itself.
  // hw_set_bits/hw_clear_bits use the atomic register aliases, so neither
  // side can lose the other's change to IMSC (and the RX bits stay as they
  // are).
  for (;;) {
    uint8_t b;
    while (uart_is_writable(uart0) && u.tx_.pop(b)) uart_get_hw(uart0)->dr = b;
    if (u.tx_.size() != 0) break;  // FIFO full: the TX interrupt will come back
    hw_clear_bits(&uart_get_hw(uart0)->imsc, UART_UARTIMSC_TXIM_BITS);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (u.tx_.size() == 0) break;
    hw_set_bits(&uart_get_hw(uart0)->imsc, UART_UARTIMSC_TXIM_BITS);
    if (!uart_is_writable(uart0)) break;
  }

  if (gotRx && u.rxNotify_ != nullptr) u.rxNotify_();

  if (u.isrTracePin_ != kNoPin) sio_hw->gpio_clr = 1u << u.isrTracePin_;
}

size_t Rp2040Uart::write(ByteSpan data) {
  // Check the free space first: SpscRing::push() counts a refused byte as a
  // drop, and a short write is not a drop (the caller retries the rest).
  const size_t free = kTxRingSize - tx_.size();
  const size_t n = data.size < free ? data.size : free;
  for (size_t i = 0; i < n; ++i) (void)tx_.push(data.data[i]);
  if (n != 0) {
    hw_set_bits(&uart_get_hw(uart0)->imsc, UART_UARTIMSC_TXIM_BITS);
    // Setting TXIM alone does not start an idle UART: the PL011 TX interrupt
    // is raised when the FIFO level crosses down to the trigger level, and
    // with an empty FIFO since reset there has been no crossing, so no
    // interrupt would come until some RX byte entered the ISR. Pend the IRQ
    // so the ISR (the only consumer of tx_) runs the refill now. If it finds
    // nothing to do it masks TXIM again.
    irq_set_pending(UART0_IRQ);
  }
  return n;
}

size_t Rp2040Uart::read(MutableByteSpan out) {
  size_t n = 0;
  while (n < out.size && rx_.pop(out[n])) ++n;
  return n;
}

}  // namespace cn
