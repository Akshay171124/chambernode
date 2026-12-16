#pragma once

#include <cstdint>

#include "hal/clock.hpp"
#include "hal/gpio.hpp"
#include "hal/status.hpp"

namespace cn {

// Frees an I2C bus held by a target that lost clock sync mid-byte
// (NXP UM10204 section 3.1.16). The lines must be plain GPIOs (not routed to
// the I2C peripheral) while this runs.
//
// Returns Ok with pulses == 0 if SDA is already high, Ok once SDA is released
// after `pulses` clocks (followed by a STOP), or BusError if SDA is still low
// after 9 clocks.
[[nodiscard]] Status recoverI2cBus(Gpio& sda, Gpio& scl, Clock& clock, uint32_t halfPeriodUs,
                                   uint8_t& pulses);

}  // namespace cn
