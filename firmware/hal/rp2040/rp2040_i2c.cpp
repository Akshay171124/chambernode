#include "hal/rp2040/rp2040_i2c.hpp"

#include "hal/i2c_recovery.hpp"
#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "pico/error.h"

namespace cn {

namespace {

// 100 kHz recovery clock: 5 us low, 5 us high (standard mode, UM10204).
constexpr uint32_t kRecoveryHalfPeriodUs = 5;
constexpr uint32_t kMinHz = 10000;
constexpr uint32_t kMaxHz = 1000000;  // Fast-mode Plus

// Timeout budget per call: a fixed allowance for START, address and STOP,
// plus twice the 9 clocks of every byte at the current rate. The BME280 "does
// not perform clock stretching" (datasheet section 6.2 p.32), so this is a
// margin choice, not a datasheet limit.
constexpr uint32_t kTimeoutBaseUs = 1000;

Status toStatus(int result, size_t expected) {
  if (result == PICO_ERROR_GENERIC) return Status::Nack;
  if (result == PICO_ERROR_TIMEOUT) return Status::Timeout;
  if (result < 0 || static_cast<size_t>(result) != expected) return Status::BusError;
  return Status::Ok;
}

}  // namespace

uint32_t Rp2040I2c::timeoutUs(size_t bytes) const {
  const uint32_t perByteUs = 2u * 9u * 1000000u / hz_ + 1u;
  return kTimeoutBaseUs + static_cast<uint32_t>(bytes) * perByteUs;
}

void Rp2040I2c::init() {
  // Pull-ups before the pins change owner: the pads come out of reset with
  // the pull-down on, and an idle I2C bus must read high.
  gpio_pull_up(sda_.pin());
  gpio_pull_up(scl_.pin());
  i2c_init(i2c0, hz_);
  gpio_set_function(sda_.pin(), GPIO_FUNC_I2C);
  gpio_set_function(scl_.pin(), GPIO_FUNC_I2C);
}

Status Rp2040I2c::write(uint8_t addr, ByteSpan data, bool stop) {
  if (data.size == 0 || addr > 0x7F) return Status::InvalidArg;
  const int r = i2c_write_timeout_us(i2c0, addr, data.data, data.size, /*nostop=*/!stop,
                                     timeoutUs(data.size));
  return toStatus(r, data.size);
}

Status Rp2040I2c::read(uint8_t addr, MutableByteSpan data) {
  if (data.size == 0 || addr > 0x7F) return Status::InvalidArg;
  const int r = i2c_read_timeout_us(i2c0, addr, data.data, data.size, /*nostop=*/false,
                                    timeoutUs(data.size));
  return toStatus(r, data.size);
}

Status Rp2040I2c::writeRead(uint8_t addr, ByteSpan tx, MutableByteSpan rx) {
  const Status st = write(addr, tx, /*stop=*/false);
  if (st != Status::Ok) return st;
  return read(addr, rx);
}

Status Rp2040I2c::setFrequency(uint32_t hz) {
  if (hz < kMinHz || hz > kMaxHz) return Status::InvalidArg;
  i2c_set_baudrate(i2c0, hz);
  hz_ = hz;
  return Status::Ok;
}

Status Rp2040I2c::recover(uint8_t& pulses) {
  // recoverI2cBus needs plain GPIOs (UM10204 section 3.1.16). Rp2040Gpio::init
  // sets the SIO direction to input before it takes the pin over, so the
  // switch drives nothing: the pull-up holds SCL high and the routine's own
  // pulses are the only SCL edges.
  sda_.init();
  scl_.init();
  const Status st = recoverI2cBus(sda_, scl_, clock_, kRecoveryHalfPeriodUs, pulses);
  gpio_set_function(sda_.pin(), GPIO_FUNC_I2C);
  gpio_set_function(scl_.pin(), GPIO_FUNC_I2C);
  return st;
}

}  // namespace cn
