#pragma once

#include <cstdint>

#include "hal/clock.hpp"

namespace cn {

// Clock for code that runs under FreeRTOS. Firmware only (not in the host
// build). nowUs() reads the 64-bit hardware timer. sleepUs() sleeps at least
// `us` (never returns early, like every Clock): it yields to the scheduler for
// whole milliseconds, re-checks the time because vTaskDelay(k) can wake after
// only k-1 ticks, and busy-waits only the final part under 1 ms. Before the
// scheduler starts (boot code) it busy-waits the whole time.
class RtosClock : public Clock {
 public:
  uint64_t nowUs() const override;
  void sleepUs(uint32_t us) override;
};

}  // namespace cn
