#pragma once

#include <cstdint>

#include "hal/clock.hpp"

namespace cn {

// The RP2040's 1 MHz system timer. It runs from boot, so there is no init().
class Rp2040Clock : public Clock {
 public:
  uint64_t nowUs() const override;
  void sleepUs(uint32_t us) override;
};

}  // namespace cn
