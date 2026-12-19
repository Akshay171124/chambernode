#include <gtest/gtest.h>

#include <cstdint>

#include "util/sleep_at_least.hpp"

namespace {

// Fake time: every now() read advances 1 us (a real timer moves too). The
// delay wakes as early as FreeRTOS allows: k ticks block for (k-1) ms + 1 us.
struct FakeTime {
  uint32_t t;
  uint32_t lastDelayEnd = 0;
  uint32_t delays = 0;
  uint32_t now() {
    return t++;
  }
  void delay(uint32_t ticks) {
    ++delays;
    t += (ticks - 1u) * 1000u + 1u;
    lastDelayEnd = t;
  }
};

uint32_t run(FakeTime& f, uint32_t us) {
  const uint32_t start = f.t;
  cn::sleepAtLeastUs(us, [&f] { return f.now(); }, [&f](uint32_t k) { f.delay(k); });
  return f.t - start;
}

}  // namespace

TEST(SleepAtLeast, NeverReturnsEarlyEvenWithShortestTickWake) {
  for (uint32_t us : {1u, 999u, 1000u, 1500u, 2000u, 2999u, 5000u, 123457u}) {
    FakeTime f{1000};
    EXPECT_GE(run(f, us), us) << us;
  }
}

TEST(SleepAtLeast, FinalBusyWaitIsUnderOneMillisecond) {
  for (uint32_t us : {1500u, 2000u, 7777u}) {
    FakeTime f{50};
    const uint32_t deadline = f.t + us;
    (void)run(f, us);
    // What was left when the last delay returned is all that was busy-waited.
    EXPECT_LE(deadline - f.lastDelayEnd, 1000u) << us;
    EXPECT_GT(f.delays, 0u) << us;
  }
}

TEST(SleepAtLeast, WorksAcrossTheTwoToThe32Wrap) {
  for (uint32_t startT : {0xFFFFFFF0u, 0xFFFFFC00u, 0xFFFFF000u}) {
    FakeTime f{startT};
    EXPECT_GE(run(f, 2500u), 2500u);
  }
}

TEST(SleepAtLeast, ZeroReturnsAtOnce) {
  FakeTime f{100};
  (void)run(f, 0u);
  EXPECT_EQ(f.delays, 0u);
  EXPECT_LE(f.t - 100u, 2u);
}
