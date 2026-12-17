#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

#include "app/phase1_services.hpp"
#include "bme280/bme280_model.h"
#include "drivers/bme280.hpp"
#include "drivers/w25q_flash.hpp"
#include "fakes/bme280_fake_device.hpp"
#include "fakes/fake_clock.hpp"
#include "fakes/fake_i2c_bus.hpp"
#include "fakes/fake_spi_bus.hpp"
#include "fakes/w25q_fake_device.hpp"

namespace {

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

// Phase1Services over the real drivers, each wired to its device model.
struct Rig {
  FakeClock clock;
  RecoveringI2cBus i2c;
  Bme280FakeDevice sensorDev{clock};
  cn::Bme280 bme{i2c, clock};
  FakeSpiBus spi;
  W25qFakeDevice flashDev{clock};
  cn::W25qFlash flash{spi, clock};
  cn::Phase1Services services{bme, flash, i2c};

  Rig() {
    i2c.attach(sensorDev);
    spi.attach(flashDev);
    bme280_model_set_environment(&sensorDev.model(), 25.0, 100000.0);
  }

  // Each chip-ID read (register 0xD0 written after an ACKed address) is one
  // Bme280::init() that reached the chip.
  size_t chipIdReads() const {
    return static_cast<size_t>(std::count(i2c.log().begin(), i2c.log().end(), "Data write: D0"));
  }
};

void expectNear25C100kPa(const cn::SensorSample& s) {
  EXPECT_LE(std::abs(s.temperatureCentiC - 2500), 1);
  EXPECT_LE(std::abs(s.pressurePaQ24_8 / 256.0 - 100000.0), 3.0);
  EXPECT_EQ(s.variant, 0x60);
}

TEST(Phase1Services, ReadSensorLazilyReinitsAfterReplug) {
  Rig r;
  cn::SensorSample s{};

  // Absent at boot: the lazy init's address phase is NACKed.
  bme280_model_set_present(&r.sensorDev.model(), false);
  EXPECT_EQ(r.services.readSensor(s), Status::Nack);
  EXPECT_EQ(r.chipIdReads(), 0u);

  // Plugged in: the next read initialises the driver first, then measures.
  bme280_model_set_present(&r.sensorDev.model(), true);
  ASSERT_EQ(r.services.readSensor(s), Status::Ok);
  expectNear25C100kPa(s);
  EXPECT_EQ(r.chipIdReads(), 1u);

  // Unplugged after a good init: the driver still thinks it is initialised,
  // so the read itself NACKs.
  bme280_model_set_present(&r.sensorDev.model(), false);
  EXPECT_EQ(r.services.readSensor(s), Status::Nack);

  // Plugged back (power-on reset state): re-init runs before the read.
  bme280_model_init(&r.sensorDev.model(), 0x60);
  bme280_model_set_environment(&r.sensorDev.model(), 25.0, 100000.0);
  s = cn::SensorSample{};
  ASSERT_EQ(r.services.readSensor(s), Status::Ok);
  expectNear25C100kPa(s);
  EXPECT_EQ(r.chipIdReads(), 2u);

  // A healthy sensor is not re-initialised on every read.
  ASSERT_EQ(r.services.readSensor(s), Status::Ok);
  EXPECT_EQ(r.chipIdReads(), 2u);
}

TEST(Phase1Services, ReadSensorReportsVariant) {
  Rig r;
  bme280_model_init(&r.sensorDev.model(), 0x58);  // a BMP280 answers the same way
  cn::SensorSample s{};
  ASSERT_EQ(r.services.readSensor(s), Status::Ok);
  EXPECT_EQ(s.variant, 0x58);
}

TEST(Phase1Services, FlashSelfTestWritesPatternAcrossPageBoundary) {
  Rig r;
  auto& mem = r.flashDev.memory();
  // Dirty the whole test sector so only a real erase leaves 0xFF behind.
  std::fill(mem.begin() + cn::kSelfTestSector, mem.begin() + cn::kSelfTestSector + 4096, 0x00);

  ASSERT_EQ(r.services.flashSelfTest(), Status::Ok);

  ASSERT_EQ(cn::kSelfTestAddr / 256, 0x3FF0u);               // starts in one page
  ASSERT_EQ((cn::kSelfTestAddr + cn::kSelfTestLen) / 256, 0x3FF1u);  // ends in the next
  for (uint32_t i = 0; i < cn::kSelfTestLen; ++i) {
    EXPECT_EQ(mem[cn::kSelfTestAddr + i], static_cast<uint8_t>((i * 7 + 3) & 0xFF)) << "offset " << i;
  }
  EXPECT_EQ(mem[0x3FF0DF], 0xFF);
  EXPECT_EQ(mem[0x3FF120], 0xFF);
  EXPECT_EQ(mem[cn::kSelfTestSector], 0xFF);
  EXPECT_EQ(mem[cn::kSelfTestSector + 4095], 0xFF);
}

TEST(Phase1Services, FlashSelfTestChecksJedecBeforeErasing) {
  FakeClock clock;
  FakeI2cBus i2c;
  cn::Bme280 bme(i2c, clock);
  FakeSpiBus spi;  // no chip: MISO floats high
  cn::W25qFlash flash(spi, clock);
  cn::Phase1Services services(bme, flash, i2c);

  EXPECT_EQ(services.flashSelfTest(), Status::WrongDevice);
  ASSERT_EQ(spi.windows().size(), 1u);  // only the JEDEC read; no erase was sent
  EXPECT_EQ(spi.windows()[0].front(), 0x9F);
  EXPECT_EQ(clock.nowUs(), 0u);
}

TEST(Phase1Services, ReadFlashIdReturnsRawJedec) {
  Rig r;
  std::array<uint8_t, 3> id{};
  ASSERT_EQ(r.services.readFlashId(id), Status::Ok);
  EXPECT_EQ(id, (std::array<uint8_t, 3>{0xEF, 0x40, 0x16}));
}

TEST(Phase1Services, SetI2cSpeedForwards) {
  Rig r;
  EXPECT_EQ(r.services.setI2cSpeed(400000), Status::Ok);
  EXPECT_EQ(r.i2c.frequencyHz(), 400000u);
  EXPECT_EQ(r.services.setI2cSpeed(100000), Status::Ok);
  EXPECT_EQ(r.i2c.frequencyHz(), 100000u);
}

TEST(Phase1Services, RecoverForwardsAndForcesReinit) {
  Rig r;
  cn::SensorSample s{};
  ASSERT_EQ(r.services.readSensor(s), Status::Ok);
  ASSERT_EQ(r.chipIdReads(), 1u);

  r.i2c.pulses = 5;
  uint8_t pulses = 0;
  EXPECT_EQ(r.services.recoverI2c(pulses), Status::Ok);
  EXPECT_EQ(r.i2c.calls, 1);
  EXPECT_EQ(pulses, 5);

  // The recovery may have cut a sensor transaction short, so the next read
  // starts with a fresh init (chip ID, soft reset, calibration).
  ASSERT_EQ(r.services.readSensor(s), Status::Ok);
  EXPECT_EQ(r.chipIdReads(), 2u);
  expectNear25C100kPa(s);
}

TEST(Phase1Services, FailedRecoverIsReportedAndStillForcesReinit) {
  Rig r;
  cn::SensorSample s{};
  ASSERT_EQ(r.services.readSensor(s), Status::Ok);

  r.i2c.pulses = 9;
  r.i2c.result = Status::BusError;
  uint8_t pulses = 0;
  EXPECT_EQ(r.services.recoverI2c(pulses), Status::BusError);
  EXPECT_EQ(pulses, 9);

  ASSERT_EQ(r.services.readSensor(s), Status::Ok);
  EXPECT_EQ(r.chipIdReads(), 2u);
}

}  // namespace

namespace {

TEST(Phase1ServicesAdapter, SubmitRunsJobsAndTakeResultReturnsThem) {
  Rig r;
  cn::JobResult res{};
  EXPECT_FALSE(r.services.takeResult(res));

  ASSERT_TRUE(r.services.submit({cn::JobKind::ReadFlashId, 3, 0}));
  ASSERT_TRUE(r.services.takeResult(res));
  EXPECT_EQ(res.token, 3);
  EXPECT_EQ(res.status, Status::Ok);
  EXPECT_EQ(res.len, 3);
  EXPECT_EQ((std::array<uint8_t, 3>{res.data[0], res.data[1], res.data[2]}),
            (std::array<uint8_t, 3>{0xEF, 0x40, 0x16}));
  EXPECT_FALSE(r.services.takeResult(res));  // taken once

  ASSERT_TRUE(r.services.submit({cn::JobKind::FlashSelfTest, 4, 0}));
  ASSERT_TRUE(r.services.takeResult(res));
  EXPECT_EQ(res.status, Status::Ok);
  EXPECT_EQ(res.len, 0);

  ASSERT_TRUE(r.services.submit({cn::JobKind::SetI2cSpeed, 5, 400000}));
  ASSERT_TRUE(r.services.takeResult(res));
  EXPECT_EQ(res.status, Status::Ok);
  EXPECT_EQ(r.i2c.frequencyHz(), 400000u);

  r.i2c.pulses = 5;
  ASSERT_TRUE(r.services.submit({cn::JobKind::I2cRecover, 6, 0}));
  ASSERT_TRUE(r.services.takeResult(res));
  EXPECT_EQ(res.status, Status::Ok);
  EXPECT_EQ(res.len, 1);
  EXPECT_EQ(res.data[0], 5);
}

TEST(Phase1ServicesAdapter, SubmitRefusedWhileResultUncollected) {
  Rig r;
  ASSERT_TRUE(r.services.submit({cn::JobKind::ReadFlashId, 1, 0}));
  EXPECT_FALSE(r.services.submit({cn::JobKind::ReadFlashId, 2, 0}));
  cn::JobResult res{};
  ASSERT_TRUE(r.services.takeResult(res));
  EXPECT_EQ(res.token, 1);
  EXPECT_TRUE(r.services.submit({cn::JobKind::ReadFlashId, 2, 0}));
}

TEST(Phase1ServicesAdapter, FailedJobCarriesStatus) {
  Rig r;
  r.i2c.pulses = 9;
  r.i2c.result = Status::BusError;
  ASSERT_TRUE(r.services.submit({cn::JobKind::I2cRecover, 1, 0}));
  cn::JobResult res{};
  ASSERT_TRUE(r.services.takeResult(res));
  EXPECT_EQ(res.status, Status::BusError);
}

}  // namespace
