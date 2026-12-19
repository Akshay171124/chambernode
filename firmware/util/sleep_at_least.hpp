#pragma once

#include <cstdint>

namespace cn {

// Sleeps for at least `us` microseconds without ever spinning for 1 ms or
// more. `now()` returns the free-running microsecond counter truncated to 32
// bits; `delay(ticks)` blocks for `ticks` scheduler ticks of 1 ms, but may
// return after only (ticks - 1) ms plus a little (the first tick can arrive
// at once), so the loop re-reads the time after each delay instead of trusting
// it. Wrap-safe: it only uses unsigned differences, so it is correct across
// the 2^32 us rollover for any us below 2^31.
template <class NowUs, class DelayTicks>
void sleepAtLeastUs(uint32_t us, NowUs now, DelayTicks delay) {
  const uint32_t deadline = now() + us;
  for (;;) {
    const uint32_t remaining = deadline - now();
    // 0 = reached; above 2^31 = the deadline is already behind us.
    if (remaining == 0u || remaining > 0x7FFFFFFFu) return;
    // Whole ms: yield. The delay may undershoot by up to a tick, which the
    // next pass absorbs. Under 1 ms: spin on the clock.
    if (remaining >= 1000u) delay(remaining / 1000u);
  }
}

}  // namespace cn
