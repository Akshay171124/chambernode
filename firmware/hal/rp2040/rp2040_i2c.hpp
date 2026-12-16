#pragma once

#include <cstddef>
#include <cstdint>

#include "hal/clock.hpp"
#include "hal/i2c_bus.hpp"
#include "hal/rp2040/rp2040_gpio.hpp"

namespace cn {

// I2C0 controller. `sda`/`scl` must be an I2C0 SDA/SCL pin pair (GP4/GP5 on
// this board); the same Gpio objects drive the lines during bus recovery.
//
// Pico SDK results map to Status as:
//   PICO_ERROR_GENERIC    -> Nack     (address not acknowledged)
//   PICO_ERROR_TIMEOUT    -> Timeout, or Nack if the latched abort source is
//                            an address/data NACK (happens under the Wokwi
//                            simulator, not on silicon; see timeoutWasNack in
//                            the .cpp). The latched interrupts are cleared.
//   short write count     -> Nack     (the SDK's report of a NACKed data byte)
//   short read count      -> BusError (never returned by the SDK; defensive)
class Rp2040I2c : public I2cBus {
 public:
  static constexpr uint32_t kDefaultHz = 100000;

  Rp2040I2c(Rp2040Gpio& sda, Rp2040Gpio& scl, Clock& clock)
      : sda_(sda), scl_(scl), clock_(clock) {}

  // Pull-ups on, I2C0 at the current frequency (100 kHz until
  // setFrequency), then the pins handed to the I2C block. Generates no bus
  // traffic.
  void init();

  // Empty data, or an address above 0x7F, is InvalidArg: the controller
  // cannot send an address-only transfer.
  [[nodiscard]] Status write(uint8_t addr, ByteSpan data, bool stop = true) override;
  [[nodiscard]] Status read(uint8_t addr, MutableByteSpan data) override;
  // write(stop = false), so the read starts with a repeated START.
  [[nodiscard]] Status writeRead(uint8_t addr, ByteSpan tx, MutableByteSpan rx) override;
  // 10 kHz .. 1 MHz, else InvalidArg (the dispatcher only asks for 100 or
  // 400 kHz). The lower bound keeps the timeout arithmetic in range.
  [[nodiscard]] Status setFrequency(uint32_t hz) override;
  // Switches both pins to SIO, runs recoverI2cBus at 100 kHz (5 us half
  // period), then gives the pins back to the I2C block. Safe to call before
  // init(): it only touches the pins.
  [[nodiscard]] Status recover(uint8_t& pulses) override;

 private:
  uint32_t timeoutUs(size_t bytes) const;

  Rp2040Gpio& sda_;
  Rp2040Gpio& scl_;
  Clock& clock_;
  uint32_t hz_ = kDefaultHz;
};

}  // namespace cn
