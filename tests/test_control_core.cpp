#include <gtest/gtest.h>

#include "app/control_core.hpp"
#include "fakes/fake_sinks.hpp"

namespace {
using cn::SensorReading;
using cn::Status;

SensorReading reading(Status st, uint32_t takenAt) {
  SensorReading r;
  r.status = st;
  r.takenAtMs = takenAt;
  return r;
}
}  // namespace

TEST(ControlCore, NoReadingMeansNoAge) {
  FakeMailbox<SensorReading> mb;
  cn::ControlCore core(mb);
  uint32_t age = 123;
  core.tick(1000);
  EXPECT_FALSE(core.lastAgeMs(age));
  mb.set(reading(Status::Nack, 900));  // a failed read does not count
  core.tick(1010);
  EXPECT_FALSE(core.lastAgeMs(age));
}

TEST(ControlCore, AgeIsWrapSafe) {
  FakeMailbox<SensorReading> mb;
  mb.set(reading(Status::Ok, 0xFFFFFFF0u));
  cn::ControlCore core(mb);
  core.tick(0x10);
  uint32_t age = 0;
  ASSERT_TRUE(core.lastAgeMs(age));
  EXPECT_EQ(age, 0x20u);
}

TEST(ControlCore, CountsTicks) {
  FakeMailbox<SensorReading> mb;
  cn::ControlCore core(mb);
  EXPECT_EQ(core.ticks(), 0u);
  core.tick(0);
  core.tick(10);
  core.tick(20);
  EXPECT_EQ(core.ticks(), 3u);
}

TEST(ControlCore, AgeKeepsGrowingAfterFailedReading) {
  FakeMailbox<SensorReading> mb;
  mb.set(reading(Status::Ok, 1000));
  cn::ControlCore core(mb);
  core.tick(1100);
  uint32_t age = 0;
  ASSERT_TRUE(core.lastAgeMs(age));
  EXPECT_EQ(age, 100u);
  mb.set(reading(Status::Nack, 1200));
  core.tick(60000);
  ASSERT_TRUE(core.lastAgeMs(age));
  EXPECT_EQ(age, 59000u);
}
