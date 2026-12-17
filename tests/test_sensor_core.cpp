#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <string>

#include "app/sensor_core.hpp"
#include "bme280/bme280_model.h"
#include "fakes/bme280_fake_device.hpp"
#include "fakes/fake_clock.hpp"
#include "fakes/fake_i2c_bus.hpp"
#include "fakes/fake_i2c_lines.hpp"
#include "fakes/fake_sinks.hpp"
#include "hal/i2c_recovery.hpp"

namespace {

using cn::CommsMessage;
using cn::JobKind;
using cn::SensorReading;
using cn::Status;

// FakeI2cBus whose recovery reports a scripted pulse count.
class RecoveringI2cBus : public FakeI2cBus {
 public:
  uint8_t pulses = 0;
  Status result = Status::Ok;
  int calls = 0;
  Status recover(uint8_t& p) override {
    ++calls;
    p = pulses;
    return result;
  }
};

// A bus whose recovery clocks the real recovery routine on fake open-drain lines.
class LinesI2cBus : public FakeI2cBus {
 public:
  LinesI2cBus(FakeI2cLines& lines, FakeClock& clock) : lines_(lines), clock_(clock) {}
  Status recover(uint8_t& p) override {
    return cn::recoverI2cBus(lines_.sda(), lines_.scl(), clock_, 5, p);
  }

 private:
  FakeI2cLines& lines_;
  FakeClock& clock_;
};

struct Rig {
  FakeClock clock;
  RecoveringI2cBus i2c;
  Bme280FakeDevice sensorDev{clock};
  cn::Bme280 bme{i2c, clock};
  FakeI2cLines lines{0};
  FakeSink<SensorReading> mailbox;
  FakeSink<CommsMessage> comms;
  cn::SensorCore core{bme, i2c, lines.sda(), lines.scl(), clock, mailbox, comms};

  Rig() { i2c.attach(sensorDev); }

  size_t chipIdReads() const {
    return static_cast<size_t>(std::count(i2c.log().begin(), i2c.log().end(), "Data write: D0"));
  }
  void unplug() { bme280_model_set_present(&sensorDev.model(), false); }
};

std::string logText(const CommsMessage& m) { return std::string(m.log.text.data()); }

TEST(SensorCore, SamplePublishesReadingWithTimestamp) {
  Rig r;
  r.core.sample(1234);
  ASSERT_EQ(r.mailbox.posted.size(), 1u);
  const SensorReading& s = r.mailbox.posted[0];
  EXPECT_EQ(s.status, Status::Ok);
  EXPECT_EQ(s.takenAtMs, 1234u);
  EXPECT_EQ(s.sample.temperatureCentiC, 2500);
  EXPECT_EQ(s.sample.variant, 0x60);
  EXPECT_TRUE(r.comms.posted.empty());
}

TEST(SensorCore, ReportsVariant) {
  Rig r;
  bme280_model_init(&r.sensorDev.model(), 0x58);  // a BMP280 answers the same way
  r.core.sample(1);
  ASSERT_EQ(r.mailbox.posted.size(), 1u);
  EXPECT_EQ(r.mailbox.posted[0].status, Status::Ok);
  EXPECT_EQ(r.mailbox.posted[0].sample.variant, 0x58);
}

TEST(SensorCore, FailedReadOfHealthySensorMarksStaleAndReinits) {
  Rig r;
  r.core.sample(0);
  ASSERT_EQ(r.chipIdReads(), 1u);

  // Read NACKs while the driver still believes it is initialised, so only the
  // stale mark can force the next init.
  r.unplug();
  r.core.sample(100);
  ASSERT_EQ(r.mailbox.posted.back().status, Status::Nack);
  EXPECT_EQ(r.mailbox.posted.back().takenAtMs, 100u);

  bme280_model_init(&r.sensorDev.model(), 0x60);
  r.core.sample(200);
  EXPECT_EQ(r.mailbox.posted.back().status, Status::Ok);
  EXPECT_EQ(r.chipIdReads(), 2u);
}

TEST(SensorCore, FullSinksAreCountedAndCoreKeepsWorking) {
  Rig r;
  EXPECT_EQ(r.core.droppedPosts(), 0u);
  r.mailbox.accept = false;
  r.comms.accept = false;

  r.core.sample(1);
  EXPECT_EQ(r.core.droppedPosts(), 1u);
  r.core.handle({JobKind::SetI2cSpeed, 3, 400000});
  EXPECT_EQ(r.core.droppedPosts(), 2u);
  EXPECT_EQ(r.i2c.frequencyHz(), 400000u);  // the job still ran
  r.core.initSensor();
  EXPECT_EQ(r.core.droppedPosts(), 3u);

  r.mailbox.accept = true;
  r.core.sample(2);
  EXPECT_EQ(r.core.droppedPosts(), 3u);  // accepted posts are not counted
  ASSERT_EQ(r.mailbox.posted.size(), 1u);
  EXPECT_EQ(r.mailbox.posted[0].status, Status::Ok);
}

TEST(SensorCore, FailedReadPublishesFailureStatus) {
  Rig r;
  r.unplug();  // device absent: the lazy init's address phase is NACKed
  r.core.sample(10);
  ASSERT_EQ(r.mailbox.posted.size(), 1u);
  EXPECT_EQ(r.mailbox.posted[0].status, Status::Nack);
  EXPECT_EQ(r.mailbox.posted[0].takenAtMs, 10u);
  EXPECT_EQ(r.chipIdReads(), 0u);

  // Plugged in: the next sample re-inits, then reads.
  bme280_model_set_present(&r.sensorDev.model(), true);
  r.core.sample(110);
  ASSERT_EQ(r.mailbox.posted.size(), 2u);
  EXPECT_EQ(r.mailbox.posted[1].status, Status::Ok);
  EXPECT_EQ(r.mailbox.posted[1].sample.temperatureCentiC, 2500);
  EXPECT_EQ(r.chipIdReads(), 1u);
}

TEST(SensorCore, LazilyReinitsAfterReplug) {
  Rig r;
  r.core.sample(0);
  ASSERT_EQ(r.chipIdReads(), 1u);

  // Unplugged after a good init: the driver still thinks it is initialised,
  // so the read itself NACKs and marks the sensor stale.
  r.unplug();
  r.core.sample(100);
  EXPECT_EQ(r.mailbox.posted.back().status, Status::Nack);

  // Plugged back (power-on reset state): re-init runs before the read.
  bme280_model_init(&r.sensorDev.model(), 0x60);
  r.core.sample(200);
  EXPECT_EQ(r.mailbox.posted.back().status, Status::Ok);
  EXPECT_EQ(r.chipIdReads(), 2u);

  // A healthy sensor is not re-initialised on every read.
  r.core.sample(300);
  EXPECT_EQ(r.mailbox.posted.back().status, Status::Ok);
  EXPECT_EQ(r.chipIdReads(), 2u);
}

TEST(SensorCore, SetI2cSpeedJobReplies) {
  Rig r;
  r.core.handle({JobKind::SetI2cSpeed, 3, 400000});
  ASSERT_EQ(r.comms.posted.size(), 1u);
  const CommsMessage& m = r.comms.posted[0];
  EXPECT_EQ(m.kind, CommsMessage::Kind::JobResult);
  EXPECT_EQ(m.result.token, 3);
  EXPECT_EQ(m.result.status, Status::Ok);
  EXPECT_EQ(m.result.len, 0);
  EXPECT_EQ(r.i2c.frequencyHz(), 400000u);
  r.core.handle({JobKind::SetI2cSpeed, 4, 100000});
  EXPECT_EQ(r.i2c.frequencyHz(), 100000u);
}

TEST(SensorCore, RecoverJobRepliesPulsesAndMarksStale) {
  Rig r;
  r.core.sample(0);
  ASSERT_EQ(r.chipIdReads(), 1u);

  r.i2c.pulses = 5;
  r.core.handle({JobKind::I2cRecover, 6, 0});
  ASSERT_EQ(r.comms.posted.size(), 1u);
  const auto& res = r.comms.posted[0].result;
  EXPECT_EQ(res.token, 6);
  EXPECT_EQ(res.status, Status::Ok);
  EXPECT_EQ(res.len, 1);
  EXPECT_EQ(res.data[0], 5);
  EXPECT_EQ(r.i2c.calls, 1);

  r.core.sample(100);
  EXPECT_EQ(r.mailbox.posted.back().status, Status::Ok);
  EXPECT_EQ(r.chipIdReads(), 2u);
}

TEST(SensorCore, FailedRecoverIsReportedAndStillForcesReinit) {
  Rig r;
  r.core.sample(0);
  r.i2c.pulses = 9;
  r.i2c.result = Status::BusError;
  r.core.handle({JobKind::I2cRecover, 7, 0});
  EXPECT_EQ(r.comms.posted[0].result.status, Status::BusError);
  EXPECT_EQ(r.comms.posted[0].result.data[0], 9);
  r.core.sample(100);
  EXPECT_EQ(r.mailbox.posted.back().status, Status::Ok);
  EXPECT_EQ(r.chipIdReads(), 2u);
}

TEST(SensorCore, StorageJobSentToSensorIsInvalidArg) {
  Rig r;
  r.core.handle({JobKind::FlashSelfTest, 9, 0});
  ASSERT_EQ(r.comms.posted.size(), 1u);
  EXPECT_EQ(r.comms.posted[0].result.token, 9);
  EXPECT_EQ(r.comms.posted[0].result.status, Status::InvalidArg);
}

TEST(SensorCore, CheckBusLogsRecoveryOnlyWhenSdaLow) {
  {
    FakeClock clock;
    FakeI2cLines lines(0);  // free bus
    LinesI2cBus bus(lines, clock);
    cn::Bme280 bme(bus, clock);
    FakeSink<SensorReading> mailbox;
    FakeSink<CommsMessage> comms;
    cn::SensorCore core(bme, bus, lines.sda(), lines.scl(), clock, mailbox, comms);
    core.checkBus();
    EXPECT_TRUE(comms.posted.empty());
    EXPECT_EQ(lines.sclRisingEdges(), 0);
    EXPECT_EQ(clock.nowUs(), cn::kPullUpSettleUs);
  }
  {
    FakeClock clock;
    FakeI2cLines lines(5);  // target holds SDA until 5 SCL pulses
    LinesI2cBus bus(lines, clock);
    cn::Bme280 bme(bus, clock);
    FakeSink<SensorReading> mailbox;
    FakeSink<CommsMessage> comms;
    cn::SensorCore core(bme, bus, lines.sda(), lines.scl(), clock, mailbox, comms);
    core.checkBus();
    ASSERT_EQ(comms.posted.size(), 1u);
    EXPECT_EQ(comms.posted[0].kind, CommsMessage::Kind::Log);
    EXPECT_EQ(logText(comms.posted[0]), "i2c recovered pulses=5");
    EXPECT_TRUE(lines.sda().read());
  }
}

TEST(SensorCore, InitSensorLogsResult) {
  Rig r;
  r.core.initSensor();
  ASSERT_EQ(r.comms.posted.size(), 1u);
  EXPECT_EQ(logText(r.comms.posted[0]), "bme280 id=0x60 ok");

  Rig absent;
  absent.unplug();
  absent.core.initSensor();
  ASSERT_EQ(absent.comms.posted.size(), 1u);
  EXPECT_EQ(logText(absent.comms.posted[0]), "bme280 error=Nack");
}

}  // namespace
