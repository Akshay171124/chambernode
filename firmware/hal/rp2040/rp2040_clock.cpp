#include "hal/rp2040/rp2040_clock.hpp"

#include "pico/time.h"

namespace cn {

uint64_t Rp2040Clock::nowUs() const { return time_us_64(); }

void Rp2040Clock::sleepUs(uint32_t us) { sleep_us(us); }

}  // namespace cn
