#pragma once

#include <cstdint>

#include "hal/clock.hpp"

namespace cn {

// Clock for code that runs under FreeRTOS. Firmware only (not in the host
// build). nowUs() reads the 64-bit hardware timer. sleepUs() yields to the
// scheduler for the whole milliseconds and busy-waits only the remainder, so
// it never spins for a tick or longer once the scheduler runs. Before the
// scheduler starts (boot code) it busy-waits the whole time.
class RtosClock : public Clock {
 public:
  uint64_t nowUs() const override;
  void sleepUs(uint32_t us) override;
};

}  // namespace cn
