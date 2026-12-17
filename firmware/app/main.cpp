// ChamberNode Phase 1 firmware: boot checks, then a superloop that turns
// request frames from UART0 into response frames.
//
// No stdio: UART0 carries only COBS frames, and pico_stdio would write plain
// text to it. Boot messages are Log frames (cmd 0x4F) instead.

#include <array>
#include <cstddef>
#include <cstdint>
#include <new>

#include "app/boot_log.hpp"
#include "app/phase1_services.hpp"
#include "app/pins.hpp"
#include "drivers/bme280.hpp"
#include "drivers/w25q_flash.hpp"
#include "hal/rp2040/rp2040_clock.hpp"
#include "hal/rp2040/rp2040_gpio.hpp"
#include "hal/rp2040/rp2040_i2c.hpp"
#include "hal/rp2040/rp2040_spi.hpp"
#include "hal/rp2040/rp2040_uart.hpp"
#include "protocol/dispatcher.hpp"
#include "protocol/frame.hpp"
#include "protocol/frame_parser.hpp"
#include "protocol/log_frame.hpp"

namespace {

// Everything lives in static storage: no heap, and the parser and dispatcher
// buffers (about 1.1 KB together) stay off the 2 KB main stack. The
// constructors only store references and pin numbers; hardware is touched
// in main(), in the order chosen there.
cn::Rp2040Clock sysClock;
cn::Rp2040Uart serial(cn::pins::kUartTx, cn::pins::kUartRx);
cn::Rp2040Gpio sdaPin(cn::pins::kI2cSda);
cn::Rp2040Gpio sclPin(cn::pins::kI2cScl);
cn::Rp2040Gpio flashCsPin(cn::pins::kFlashCs);
cn::Rp2040I2c i2c(sdaPin, sclPin, sysClock);
cn::Rp2040Spi spi(flashCsPin, cn::pins::kSpiSck, cn::pins::kSpiMosi, cn::pins::kSpiMiso);
cn::Bme280 bme(i2c, sysClock);
cn::W25qFlash flash(spi, sysClock);
cn::Phase1Services services(bme, flash, i2c);
cn::FrameParser parser;
cn::Dispatcher dispatcher(services, sysClock);

// Dispatcher::handle refuses a buffer smaller than kMaxEncodedFrame.
std::array<uint8_t, cn::kMaxEncodedFrame> txFrame{};

// Unsolicited frames number themselves; request seq values belong to the
// host, which matches responses by seq and cmd | 0x80.
uint8_t logSeq = 0;

// Time for the weak internal pull-up to lift an idle SDA line before it is
// sampled. An allowance chosen with a wide margin, not a measured value.
constexpr uint32_t kPullUpSettleUs = 100;

// serial.write() is non-blocking and may accept only part of a frame (0 when
// the TX ring is full), so loop until every byte is accepted. The UART
// interrupt drains the ring meanwhile. Interim only: Task 7 replaces this
// with a yielding wrapper in CommsTask.
void writeAll(cn::ByteSpan data) {
  size_t sent = 0;
  while (sent < data.size) {
    sent += serial.write(cn::ByteSpan(data.data + sent, data.size - sent));
  }
}

void sendLog(const cn::BootLogLine& line) {
  const size_t n = cn::encodeLogFrame(logSeq++, line.level, line.text.data(),
                                      cn::MutableByteSpan(txFrame));
  if (n != 0) writeAll(cn::ByteSpan(txFrame.data(), n));
}

// If the controller restarts while a target is sending a 0 bit, the target
// keeps SDA low and waits for clocks that never come (UM10204 3.1.16). Check
// SDA as a plain input with its pull-up before the I2C block owns the pins.
// SCL stays an undriven input here, so the recovery's own clocks are the only
// SCL edges.
void checkI2cBus() {
  sdaPin.init();
  sdaPin.setInput(cn::Pull::Up);
  sclPin.init();
  sclPin.setInput(cn::Pull::Up);
  sysClock.sleepUs(kPullUpSettleUs);
  if (sdaPin.read()) return;

  uint8_t pulses = 0;
  const cn::Status st = i2c.recover(pulses);
  sendLog(cn::i2cRecoveryLine(st, pulses));
}

void serveFrames() {
  uint8_t rx[64];
  const size_t n = serial.read(cn::MutableByteSpan(rx));
  for (size_t i = 0; i < n; ++i) {
    if (!parser.push(rx[i])) continue;
    const size_t len =
        dispatcher.handle(parser.frame(), parser.frameCrc(), cn::MutableByteSpan(txFrame));
    if (len != 0) writeAll(cn::ByteSpan(txFrame.data(), len));
    // Interim: the services run a job inside handle(), so its result is ready now.
    cn::JobResult done;
    if (services.takeResult(done)) {
      const size_t doneLen = dispatcher.complete(done, cn::MutableByteSpan(txFrame));
      if (doneLen != 0) writeAll(cn::ByteSpan(txFrame.data(), doneLen));
    }
  }
}

}  // namespace

// The firmware never allocates. The compiler still references operator delete
// from the deleting destructors of classes with virtual destructors; nothing
// calls them. With the SDK's allocation overrides disabled (CMakeLists.txt),
// these definitions keep free() out of the image, and an accidental delete
// executes an undefined instruction (HardFault) instead of corrupting memory.
void operator delete(void*) noexcept { __builtin_trap(); }
void operator delete(void*, std::size_t) noexcept { __builtin_trap(); }

int main() {
  serial.init();

  checkI2cBus();
  i2c.init();
  spi.init();

  const cn::Status sensorSt = bme.init();
  sendLog(cn::sensorInitLine(sensorSt, static_cast<uint8_t>(bme.variant())));

  const cn::Status flashSt = flash.init();
  sendLog(cn::flashInitLine(flashSt, flash.jedecId()));

  for (;;) serveFrames();
}
