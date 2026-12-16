#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

#include "bme280/bme280_model.h"
#include "drivers/bme280_compensation.hpp"

namespace {

constexpr uint8_t kAddr = 0x76;

// One write transaction: address, then the bytes verbatim, then STOP.
void writeBytes(bme280_model_t& m, std::initializer_list<uint8_t> bytes) {
  ASSERT_TRUE(bme280_model_i2c_connect(&m, kAddr, false));
  for (const uint8_t b : bytes) {
    ASSERT_TRUE(bme280_model_i2c_write(&m, b));
  }
  bme280_model_i2c_stop(&m);
}

// Register pointer write, STOP, then a read transaction of `n` bytes.
void readRegs(bme280_model_t& m, uint8_t reg, uint8_t* out, size_t n) {
  writeBytes(m, {reg});
  ASSERT_TRUE(bme280_model_i2c_connect(&m, kAddr, true));
  for (size_t i = 0; i < n; ++i) {
    out[i] = bme280_model_i2c_read(&m);
  }
  bme280_model_i2c_stop(&m);
}

uint8_t readReg(bme280_model_t& m, uint8_t reg) {
  uint8_t v = 0;
  readRegs(m, reg, &v, 1);
  return v;
}

bme280_model_t makeModel(uint8_t id = 0x60) {
  bme280_model_t m;
  bme280_model_init(&m, id);
  return m;
}

}  // namespace

TEST(Bme280Model, ChipIdPerVariant) {
  bme280_model_t bme = makeModel();
  EXPECT_EQ(readReg(bme, 0xD0), 0x60);
  bme280_model_t bmp = makeModel(0x58);
  EXPECT_EQ(readReg(bmp, 0xD0), 0x58);
}

TEST(Bme280Model, NacksWrongAddressOrAbsent) {
  bme280_model_t m = makeModel();
  EXPECT_FALSE(bme280_model_i2c_connect(&m, 0x77, false));
  EXPECT_FALSE(bme280_model_i2c_connect(&m, 0x77, true));
  bme280_model_set_present(&m, false);
  EXPECT_FALSE(bme280_model_i2c_connect(&m, kAddr, false));
  bme280_model_set_present(&m, true);
  EXPECT_TRUE(bme280_model_i2c_connect(&m, kAddr, false));
}

TEST(Bme280Model, CalibrationBytesAreWorkedExample) {
  bme280_model_t m = makeModel();
  uint8_t b[2] = {};
  readRegs(m, 0x88, b, 2);
  EXPECT_EQ(b[0], 0x70);
  EXPECT_EQ(b[1], 0x6B);
  // Auto-increment across the whole block: P9 (0x9E..0x9F) = 6000 = 0x1770.
  uint8_t last[2] = {};
  readRegs(m, 0x9E, last, 2);
  EXPECT_EQ(last[0], 0x70);
  EXPECT_EQ(last[1], 0x17);
}

TEST(Bme280Model, ForcedMeasurementTiming) {
  bme280_model_t m = makeModel();
  bme280_model_set_environment(&m, 25.0, 100000.0);
  writeBytes(m, {0xF4, 0x25});  // osrs_t x1, osrs_p x1, forced
  EXPECT_EQ(readReg(m, 0xF3) & 0x08, 0x08);
  EXPECT_EQ(bme280_model_busy_remaining_us(&m), 5500u);  // typical, Appendix 9.1
  bme280_model_advance_us(&m, 5499);
  EXPECT_EQ(readReg(m, 0xF3) & 0x08, 0x08);
  EXPECT_EQ(bme280_model_busy_remaining_us(&m), 1u);
  bme280_model_advance_us(&m, 1);
  EXPECT_EQ(readReg(m, 0xF3) & 0x08, 0x00);
  EXPECT_EQ(bme280_model_busy_remaining_us(&m), 0u);
  EXPECT_EQ(readReg(m, 0xF4) & 0x03, 0x00);  // back to sleep
  EXPECT_EQ(readReg(m, 0xF4) & 0xFC, 0x24);  // osrs settings preserved
}

TEST(Bme280Model, SoftResetSetsImUpdate) {
  bme280_model_t m = makeModel();
  writeBytes(m, {0xF5, 0xA0});
  writeBytes(m, {0xE0, 0xB6});
  EXPECT_EQ(readReg(m, 0xF3) & 0x01, 0x01);
  EXPECT_EQ(readReg(m, 0xF5), 0x00);  // reset value restored
  bme280_model_advance_us(&m, 1999);
  EXPECT_EQ(readReg(m, 0xF3) & 0x01, 0x01);
  bme280_model_advance_us(&m, 1);
  EXPECT_EQ(readReg(m, 0xF3) & 0x01, 0x00);
  EXPECT_EQ(readReg(m, 0xD0), 0x60);  // chip id survives reset

  // Any other value written to the reset register has no effect.
  writeBytes(m, {0xF5, 0xA0});
  writeBytes(m, {0xE0, 0x12});
  EXPECT_EQ(readReg(m, 0xF3) & 0x01, 0x00);
  EXPECT_EQ(readReg(m, 0xF5), 0xA0);
  EXPECT_EQ(readReg(m, 0xE0), 0x00);
}

TEST(Bme280Model, WritesArePairsNotAutoIncrement) {
  bme280_model_t m = makeModel();
  uint8_t before[3] = {};
  readRegs(m, 0xF6, before, 1);
  readRegs(m, 0xF7, before, 3);  // data regs at reset: 0x80 0x00 0x00
  writeBytes(m, {0xF4, 0x20, 0xF5, 0xA0});  // sleep mode, so no measurement
  EXPECT_EQ(readReg(m, 0xF4), 0x20);
  EXPECT_EQ(readReg(m, 0xF5), 0xA0);
  EXPECT_EQ(readReg(m, 0xF6), 0x00);  // untouched
  EXPECT_EQ(before[0], 0x80);
}

TEST(Bme280Model, EnvironmentRoundTrip) {
  struct Case {
    double tempC;
    double pressurePa;
  };
  const Case cases[] = {{25.00, 100000.0}, {-10.50, 90000.0}, {60.00, 110000.0}};
  for (const Case& c : cases) {
    SCOPED_TRACE(c.tempC);
    bme280_model_t m = makeModel();
    bme280_model_set_environment(&m, c.tempC, c.pressurePa);
    writeBytes(m, {0xF4, 0x25});
    bme280_model_advance_us(&m, 5500);
    uint8_t d[6] = {};
    readRegs(m, 0xF7, d, 6);  // burst read, shadowing
    const int32_t adcP = (d[0] << 12) | (d[1] << 4) | (d[2] >> 4);
    const int32_t adcT = (d[3] << 12) | (d[4] << 4) | (d[5] >> 4);
    // x1 oversampling is 16-bit: low 4 bits of the 20-bit value are zero.
    EXPECT_EQ(adcP & 0xF, 0);
    EXPECT_EQ(adcT & 0xF, 0);
    EXPECT_EQ(d[2] & 0x0F, 0);
    EXPECT_EQ(d[5] & 0x0F, 0);

    int32_t tFine = 0;
    const int32_t t = bme280_model_compensate_t(&m, adcT, &tFine);
    EXPECT_NEAR(t, static_cast<int32_t>(c.tempC * 100.0), 1);
    const uint32_t p = bme280_model_compensate_p(&m, adcP, tFine);
    EXPECT_NEAR(p / 256.0, c.pressurePa, 3.0);

    // The firmware's independent C++ routines agree with the C model.
    uint8_t cal[24] = {};
    readRegs(m, 0x88, cal, 24);
    std::array<uint8_t, 24> raw{};
    for (size_t i = 0; i < 24; ++i) raw[i] = cal[i];
    const cn::Bme280Calibration cc = cn::parseBme280Calibration(raw);
    int32_t tFine2 = 0;
    EXPECT_EQ(cn::compensateTemperature(adcT, cc, tFine2), t);
    EXPECT_EQ(tFine2, tFine);
    EXPECT_EQ(cn::compensatePressure(adcP, tFine2, cc), p);
  }
}

TEST(Bme280Model, ModelCompensationMatchesDatasheetExample) {
  bme280_model_t m = makeModel();
  int32_t tFine = 0;
  EXPECT_EQ(bme280_model_compensate_t(&m, 519888, &tFine), 2508);
  EXPECT_EQ(tFine, 128422);
  EXPECT_EQ(bme280_model_compensate_p(&m, 415148, tFine), 25767233u);
}

TEST(Bme280Model, StuckNeverFinishes) {
  bme280_model_t m = makeModel();
  bme280_model_set_stuck(&m, true);
  writeBytes(m, {0xF4, 0x25});
  bme280_model_advance_us(&m, 1000000);
  EXPECT_EQ(readReg(m, 0xF3) & 0x08, 0x08);
  EXPECT_GT(bme280_model_busy_remaining_us(&m), 0u);
  bme280_model_set_stuck(&m, false);
  bme280_model_advance_us(&m, 1000000);
  EXPECT_EQ(readReg(m, 0xF3) & 0x08, 0x00);
}

TEST(Bme280Model, SkippedPressureReads0x80000) {
  bme280_model_t m = makeModel();
  bme280_model_set_environment(&m, 25.0, 100000.0);
  writeBytes(m, {0xF4, 0x21});  // osrs_t x1, osrs_p skipped, forced
  bme280_model_advance_us(&m, 10000);
  uint8_t d[6] = {};
  readRegs(m, 0xF7, d, 6);
  EXPECT_EQ(d[0], 0x80);
  EXPECT_EQ(d[1], 0x00);
  EXPECT_EQ(d[2], 0x00);
  EXPECT_NE((d[3] << 12) | (d[4] << 4) | (d[5] >> 4), 0x80000);
}
