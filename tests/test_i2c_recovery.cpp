#include <gtest/gtest.h>

#include "fakes/fake_clock.hpp"
#include "fakes/fake_i2c_lines.hpp"
#include "hal/i2c_recovery.hpp"

TEST(I2cRecovery, FreeBusNeedsNoPulses) {
  FakeI2cLines lines(/*releaseAfterPulses=*/0);
  FakeClock clock;
  uint8_t pulses = 99;
  EXPECT_EQ(cn::recoverI2cBus(lines.sda(), lines.scl(), clock, 5, pulses), cn::Status::Ok);
  EXPECT_EQ(pulses, 0);
  EXPECT_EQ(lines.sclRisingEdges(), 0);
}

TEST(I2cRecovery, StuckTargetReleasedAfterThree) {
  FakeI2cLines lines(/*releaseAfterPulses=*/3);
  FakeClock clock;
  uint8_t pulses = 0;
  EXPECT_EQ(cn::recoverI2cBus(lines.sda(), lines.scl(), clock, 5, pulses), cn::Status::Ok);
  EXPECT_EQ(pulses, 3);
  EXPECT_EQ(lines.sclRisingEdges(), 4);  // 3 recovery clocks + SCL release in the STOP
  EXPECT_TRUE(lines.lastEdgeIsStop());  // final event: SDA rises while SCL is high
  EXPECT_TRUE(lines.sda().read());
  EXPECT_TRUE(lines.scl().read());
}

TEST(I2cRecovery, NeverReleasedGivesBusErrorAfterNine) {
  FakeI2cLines lines(/*releaseAfterPulses=*/-1);
  FakeClock clock;
  uint8_t pulses = 0;
  EXPECT_EQ(cn::recoverI2cBus(lines.sda(), lines.scl(), clock, 5, pulses), cn::Status::BusError);
  EXPECT_EQ(pulses, 9);
  EXPECT_EQ(lines.sclRisingEdges(), 9);  // no STOP attempted
}

TEST(I2cRecovery, ReleasedOnNinthPulseStillSucceeds) {
  FakeI2cLines lines(/*releaseAfterPulses=*/9);
  FakeClock clock;
  uint8_t pulses = 0;
  EXPECT_EQ(cn::recoverI2cBus(lines.sda(), lines.scl(), clock, 5, pulses), cn::Status::Ok);
  EXPECT_EQ(pulses, 9);
}

TEST(I2cRecovery, PulsesUseHalfPeriodTiming) {
  FakeI2cLines lines(/*releaseAfterPulses=*/2);
  FakeClock clock;
  uint8_t pulses = 0;
  ASSERT_EQ(cn::recoverI2cBus(lines.sda(), lines.scl(), clock, 5, pulses), cn::Status::Ok);
  // 1 settle + 2 pulses x 2 half periods + 4 around the STOP.
  EXPECT_EQ(clock.nowUs(), (1u + 2u * 2u + 4u) * 5u);
}

// Task 15 measures this on the real capture: SCL rising edges seen before the
// first SDA rising edge equals the number of recovery clocks.
TEST(I2cRecovery, SclRisesBeforeFirstSdaRiseEqualsReleaseCount) {
  FakeI2cLines lines(/*releaseAfterPulses=*/5);
  FakeClock clock;
  uint8_t pulses = 0;
  ASSERT_EQ(cn::recoverI2cBus(lines.sda(), lines.scl(), clock, 5, pulses), cn::Status::Ok);
  int sclRises = 0;
  bool found = false;
  for (const auto& e : lines.events()) {
    if (e.isSda && e.rising) {
      found = true;
      break;
    }
    if (!e.isSda && e.rising) ++sclRises;
  }
  EXPECT_TRUE(found);
  EXPECT_EQ(sclRises, 5);
  EXPECT_EQ(pulses, 5);
}
