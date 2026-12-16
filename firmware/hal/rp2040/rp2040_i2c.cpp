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

// Abort reasons that mean "the target did not acknowledge" (7-bit address
// or data byte).
constexpr uint32_t kNoAckAbortBits =
    I2C_IC_TX_ABRT_SOURCE_ABRT_7B_ADDR_NOACK_BITS | I2C_IC_TX_ABRT_SOURCE_ABRT_TXDATA_NOACK_BITS;

// Called after PICO_ERROR_TIMEOUT. On a timeout the SDK skips its abort
// handling (pico-sdk 2.3.1 i2c.c:178-179 and 223-224): it never reads
// IC_TX_ABRT_SOURCE and never clears TX_ABRT or STOP_DET. Read the source
// first, then clear every latched interrupt (and the source) with one read
// of IC_CLR_INTR, so nothing stale reaches the next transfer, where the SDK
// would see the old abort reason and report a NACK that did not happen.
//
// On silicon a NACK sets TX_EMPTY, so the SDK takes its normal abort path and
// returns PICO_ERROR_GENERIC (address) or a short count (data); after a real
// timeout the source is 0 and the result stays Timeout. The NACK branch here
// exists for the Wokwi simulator (rp2040js, peripherals/i2c.ts): an address
// NACK calls abort(ABRT_7B_ADDR_NOACK), which flushes the TX FIFO and raises
// only TX_ABRT (i2c.ts:225-230, 284-296). TX_EMPTY is only raised when a
// command is taken from the FIFO (i2c.ts:256-258), so the SDK's TX_EMPTY
// wait (i2c.c:170-176) runs to its deadline. There, reading the source
// clears only the source (i2c.ts:434-437); TX_ABRT and STOP_DET stay set
// until IC_CLR_INTR (i2c.ts:383-396).
bool timeoutWasNack() {
  i2c_hw_t* hw = i2c_get_hw(i2c0);
  const uint32_t source = hw->tx_abrt_source;
  (void)hw->clr_intr;  // read-to-clear
  return (source & kNoAckAbortBits) != 0;
}

// `shortCount` is what a result below `expected` means for this direction.
Status toStatus(int result, size_t expected, Status shortCount) {
  if (result == PICO_ERROR_GENERIC) return Status::Nack;
  if (result == PICO_ERROR_TIMEOUT) return timeoutWasNack() ? Status::Nack : Status::Timeout;
  if (result < 0) return Status::BusError;
  return static_cast<size_t>(result) == expected ? Status::Ok : shortCount;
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
  // A write returns a short count only for ABRT_TXDATA_NOACK (i2c.c:229-231):
  // the target NACKed a data byte.
  return toStatus(r, data.size, Status::Nack);
}

Status Rp2040I2c::read(uint8_t addr, MutableByteSpan data) {
  if (data.size == 0 || addr > 0x7F) return Status::InvalidArg;
  const int r = i2c_read_timeout_us(i2c0, addr, data.data, data.size, /*nostop=*/false,
                                    timeoutUs(data.size));
  // A read never returns a short count (i2c.c:317-331); BusError is only a
  // defensive mapping in case it ever does.
  return toStatus(r, data.size, Status::BusError);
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
