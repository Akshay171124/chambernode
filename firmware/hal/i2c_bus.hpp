#pragma once

#include <cstdint>

#include "hal/span.hpp"
#include "hal/status.hpp"

namespace cn {

// Abstract I2C controller. Drivers depend on this interface, never on the
// Pico SDK, so they run unchanged against FakeI2cBus on the host.
// `addr` is the 7-bit address (unshifted).
class I2cBus {
 public:
  virtual ~I2cBus() = default;
  // `stop=false` leaves the bus open so the next transfer starts with a
  // repeated START.
  [[nodiscard]] virtual Status write(uint8_t addr, ByteSpan data, bool stop = true) = 0;
  // The controller NACKs the last byte read.
  [[nodiscard]] virtual Status read(uint8_t addr, MutableByteSpan data) = 0;
  // Write `tx`, repeated START (no STOP in between), then read `rx`.
  [[nodiscard]] virtual Status writeRead(uint8_t addr, ByteSpan tx, MutableByteSpan rx) = 0;
  [[nodiscard]] virtual Status setFrequency(uint32_t hz) = 0;
  // Run bus recovery; `pulses` receives the number of SCL clocks needed.
  [[nodiscard]] virtual Status recover(uint8_t& pulses) = 0;
};

}  // namespace cn
