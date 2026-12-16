#include "hal/i2c_recovery.hpp"

namespace cn {

namespace {
// A target mid-byte has at most 8 data bits left; the 9th clock is its ACK
// bit, after which it must release SDA (UM10204 section 3.1.16).
constexpr uint8_t kMaxPulses = 9;
}  // namespace

Status recoverI2cBus(Gpio& sda, Gpio& scl, Clock& clock, uint32_t halfPeriodUs,
                     uint8_t& pulses) {
  pulses = 0;
  sda.setInput(Pull::Up);
  scl.setInput(Pull::Up);
  clock.sleepUs(halfPeriodUs);
  if (sda.read()) return Status::Ok;

  while (pulses < kMaxPulses) {
    scl.setOutput(false);
    clock.sleepUs(halfPeriodUs);
    scl.setInput(Pull::Up);
    clock.sleepUs(halfPeriodUs);
    ++pulses;
    if (sda.read()) break;
  }
  if (!sda.read()) return Status::BusError;

  // STOP: SDA low->high while SCL is high.
  scl.setOutput(false);
  clock.sleepUs(halfPeriodUs);
  sda.setOutput(false);
  clock.sleepUs(halfPeriodUs);
  scl.setInput(Pull::Up);
  clock.sleepUs(halfPeriodUs);
  sda.setInput(Pull::Up);
  clock.sleepUs(halfPeriodUs);
  return Status::Ok;
}

}  // namespace cn
