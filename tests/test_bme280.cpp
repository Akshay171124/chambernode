#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "bme280/bme280_model.h"
#include "fakes/bme280_fake_device.hpp"
#include "drivers/bme280.hpp"
#include "fakes/fake_clock.hpp"
#include "fakes/fake_i2c_bus.hpp"

namespace {

using cn::Bme280;
using cn::Bme280Reading;
using cn::Bme280Variant;
using cn::Status;

struct Bme280Driver : ::testing::Test {
  FakeClock clock;
  FakeI2cBus bus;
  Bme280FakeDevice dev{clock};
  Bme280 sensor{bus, clock};

  void SetUp() override { bus.attach(dev); }

  size_t count(const std::string& s) const {
    return static_cast<size_t>(std::count(bus.log().begin(), bus.log().end(), s));
  }
};

TEST_F(Bme280Driver, InitReadsIdWithRepeatedStart) {
  ASSERT_EQ(sensor.init(), Status::Ok);
  const std::vector<std::string> expect = {"Start", "Address write: 76", "ACK", "Data write: D0", "ACK",
                                           "Start repeat", "Address read: 76", "ACK", "Data read: 60",
                                           "NACK", "Stop"};
  ASSERT_GE(bus.log().size(), expect.size());
  EXPECT_TRUE(std::equal(expect.begin(), expect.end(), bus.log().begin()));
  EXPECT_TRUE(sensor.initialized());
}

TEST(Bme280Variants, InitDetectsVariants) {
  struct Case { uint8_t id; Status st; Bme280Variant v; };
  const Case cases[] = {{0x60, Status::Ok, Bme280Variant::Bme280},
                        {0x58, Status::Ok, Bme280Variant::Bmp280},
                        {0x55, Status::WrongDevice, Bme280Variant::Unknown}};
  for (const auto& c : cases) {
    FakeClock clock;
    FakeI2cBus bus;
    Bme280FakeDevice dev(clock, c.id);
    bus.attach(dev);
    Bme280 s(bus, clock);
    EXPECT_EQ(s.init(), c.st) << "id " << int(c.id);
    EXPECT_EQ(s.variant(), c.v);
    EXPECT_EQ(s.initialized(), c.st == Status::Ok);
  }
}

TEST_F(Bme280Driver, InitAbsentIsNack) {
  bme280_model_set_present(&dev.model(), false);
  EXPECT_EQ(sensor.init(), Status::Nack);
  EXPECT_FALSE(sensor.initialized());
}

TEST_F(Bme280Driver, InitLoadsWorkedExampleCalibration) {
  ASSERT_EQ(sensor.init(), Status::Ok);
  const auto& c = sensor.calibration();
  EXPECT_EQ(c.t1, 27504);
  EXPECT_EQ(c.t2, 26435);
  EXPECT_EQ(c.t3, -1000);
  EXPECT_EQ(c.p1, 36477);
  EXPECT_EQ(c.p2, -10685);
  EXPECT_EQ(c.p3, 3024);
  EXPECT_EQ(c.p4, 2855);
  EXPECT_EQ(c.p5, 140);
  EXPECT_EQ(c.p6, -7);
  EXPECT_EQ(c.p7, 15500);
  EXPECT_EQ(c.p8, -14600);
  EXPECT_EQ(c.p9, 6000);
}

TEST_F(Bme280Driver, InitSoftResetsAndWaitsStartup) {
  ASSERT_EQ(sensor.init(), Status::Ok);
  EXPECT_EQ(count("Data write: E0"), 1u);
  EXPECT_EQ(count("Data write: B6"), 1u);
  EXPECT_GE(clock.nowUs(), 2000u);
}

// Reports im_update (status bit 0) set forever, to exercise the init timeout.
class ImUpdateStuckDevice : public Bme280FakeDevice {
 public:
  using Bme280FakeDevice::Bme280FakeDevice;
  bool connect(uint8_t a, bool r) override {
    if (!r) firstByte_ = true;
    return Bme280FakeDevice::connect(a, r);
  }
  bool write(uint8_t b) override {
    if (firstByte_) reg_ = b;
    firstByte_ = false;
    return Bme280FakeDevice::write(b);
  }
  uint8_t read() override {
    const uint8_t v = Bme280FakeDevice::read();
    return reg_ == 0xF3 ? static_cast<uint8_t>(v | 0x01) : v;
  }

 private:
  bool firstByte_ = false;
  uint8_t reg_ = 0;
};

TEST(Bme280Init, ImUpdateStuckTimesOutAfter10ms) {
  FakeClock clock;
  FakeI2cBus bus;
  ImUpdateStuckDevice dev(clock);
  bus.attach(dev);
  Bme280 s(bus, clock);
  EXPECT_EQ(s.init(), Status::Timeout);
  EXPECT_FALSE(s.initialized());
  // 2 ms start-up, then 11 polls separated by 10 sleeps of 1 ms.
  EXPECT_EQ(clock.nowUs(), 2000u + 10000u);
}

TEST_F(Bme280Driver, ReadBeforeInitIsNotInitialized) {
  Bme280Reading r{};
  EXPECT_EQ(sensor.read(r), Status::NotInitialized);
  EXPECT_TRUE(bus.log().empty());
}

TEST_F(Bme280Driver, ReadMatchesEnvironment) {
  ASSERT_EQ(sensor.init(), Status::Ok);
  const struct { double t, p; } envs[] = {{25.0, 100000.0}, {-10.5, 90000.0}, {60.0, 110000.0}};
  for (const auto& e : envs) {
    bme280_model_set_environment(&dev.model(), e.t, e.p);
    Bme280Reading r{};
    ASSERT_EQ(sensor.read(r), Status::Ok);
    EXPECT_LE(std::abs(r.temperatureCentiC - static_cast<int32_t>(std::lround(e.t * 100))), 1);
    EXPECT_LE(std::abs(r.pressurePaQ24_8 / 256.0 - e.p), 3.0);
  }
}

TEST_F(Bme280Driver, ReadUsesForcedModeAndOneBurst) {
  ASSERT_EQ(sensor.init(), Status::Ok);
  const size_t before = bus.log().size();
  Bme280Reading r{};
  ASSERT_EQ(sensor.read(r), Status::Ok);
  const std::vector<std::string> log(bus.log().begin() + static_cast<long>(before), bus.log().end());
  const auto at = std::search_n(log.begin(), log.end(), 1, std::string("Data write: F4"));
  ASSERT_NE(at, log.end());
  EXPECT_EQ(*(at + 1), "ACK");
  EXPECT_EQ(*(at + 2), "Data write: 25");
  size_t f7 = 0, reads = 0;
  for (size_t i = 0; i < log.size(); ++i) {
    if (log[i] == "Data write: F7") {
      ++f7;
      for (size_t j = i; j < log.size(); ++j)
        if (log[j].rfind("Data read", 0) == 0) ++reads;
    }
  }
  EXPECT_EQ(f7, 1u);
  EXPECT_EQ(reads, 6u);
}

TEST_F(Bme280Driver, ReadWaitsAtLeastMaxMeasurementTime) {
  ASSERT_EQ(sensor.init(), Status::Ok);
  const uint64_t t0 = clock.nowUs();
  Bme280Reading r{};
  ASSERT_EQ(sensor.read(r), Status::Ok);
  EXPECT_GE(clock.nowUs() - t0, 6425u);
}

TEST_F(Bme280Driver, StuckMeasurementTimesOut) {
  ASSERT_EQ(sensor.init(), Status::Ok);
  bme280_model_set_stuck(&dev.model(), true);
  const uint64_t t0 = clock.nowUs();
  Bme280Reading r{};
  EXPECT_EQ(sensor.read(r), Status::Timeout);
  // 6425 us max wait, then 51 polls separated by 50 sleeps of 1 ms.
  EXPECT_EQ(clock.nowUs() - t0, 6425u + 50000u);
}

TEST_F(Bme280Driver, SensorUnpluggedAfterInitNacks) {
  ASSERT_EQ(sensor.init(), Status::Ok);
  bme280_model_set_present(&dev.model(), false);
  Bme280Reading r{};
  EXPECT_EQ(sensor.read(r), Status::Nack);
}

// Test-local device that tracks the register pointer and can inject faults.
class ScriptedDevice : public Bme280FakeDevice {
 public:
  using Bme280FakeDevice::Bme280FakeDevice;
  int nackReadOfReg = -1;   // NACK the read phase that follows a write of this register
  int nackWriteOfReg = -1;  // NACK the first data byte when it is this register
  int measuringPolls = 0;   // status polls after ctrl_meas that still report measuring

  bool connect(uint8_t a, bool r) override {
    if (r && static_cast<int>(reg_) == nackReadOfReg) return false;
    if (!r) firstByte_ = true;
    return Bme280FakeDevice::connect(a, r);
  }
  bool write(uint8_t b) override {
    if (firstByte_) {
      reg_ = b;
      if (static_cast<int>(b) == nackWriteOfReg) return false;
    } else if (reg_ == 0xF4) {
      pollsLeft_ = measuringPolls;
    }
    firstByte_ = false;
    return Bme280FakeDevice::write(b);
  }
  uint8_t read() override {
    uint8_t v = Bme280FakeDevice::read();
    if (reg_ == 0xF3 && pollsLeft_ > 0) {
      --pollsLeft_;
      v = static_cast<uint8_t>(v | 0x08);
    }
    return v;
  }

 private:
  bool firstByte_ = false;
  uint8_t reg_ = 0;
  int pollsLeft_ = 0;
};

struct Bme280Faults : ::testing::Test {
  FakeClock clock;
  FakeI2cBus bus;
  ScriptedDevice dev{clock};
  Bme280 sensor{bus, clock};
  void SetUp() override { bus.attach(dev); }
};

TEST_F(Bme280Faults, InitNackAtResetFails) {
  dev.nackWriteOfReg = 0xE0;
  EXPECT_EQ(sensor.init(), Status::Nack);
  EXPECT_FALSE(sensor.initialized());
}

TEST_F(Bme280Faults, InitNackAtImUpdatePollFails) {
  dev.nackReadOfReg = 0xF3;
  EXPECT_EQ(sensor.init(), Status::Nack);
  EXPECT_FALSE(sensor.initialized());
}

TEST_F(Bme280Faults, InitNackAtCalibrationBurstFails) {
  dev.nackReadOfReg = 0x88;
  EXPECT_EQ(sensor.init(), Status::Nack);
  EXPECT_FALSE(sensor.initialized());
}

TEST_F(Bme280Faults, ReadNackAtMeasuringPollIsNack) {
  ASSERT_EQ(sensor.init(), Status::Ok);
  dev.nackReadOfReg = 0xF3;
  Bme280Reading r{};
  EXPECT_EQ(sensor.read(r), Status::Nack);
}

TEST_F(Bme280Faults, ReadNackAtDataBurstIsNack) {
  ASSERT_EQ(sensor.init(), Status::Ok);
  dev.nackReadOfReg = 0xF7;
  Bme280Reading r{};
  EXPECT_EQ(sensor.read(r), Status::Nack);
}

TEST_F(Bme280Faults, MeasuringClearsAfterSeveralPollsStillSucceeds) {
  ASSERT_EQ(sensor.init(), Status::Ok);
  dev.measuringPolls = 3;
  const uint64_t t0 = clock.nowUs();
  Bme280Reading r{};
  ASSERT_EQ(sensor.read(r), Status::Ok);
  // 6425 us max wait plus one 1 ms sleep per poll that still saw `measuring`.
  EXPECT_EQ(clock.nowUs() - t0, 6425u + 3000u);
}

}  // namespace
