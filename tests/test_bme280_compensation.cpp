#include <gtest/gtest.h>

#include <array>
#include <cstdint>

#include "drivers/bme280_compensation.hpp"

namespace {

// Bosch compensation example coefficients (BMP280 datasheet section 3.12; the
// BME280 uses the same integer routines for T and P).
cn::Bme280Calibration workedExample() {
  return cn::Bme280Calibration{27504, 26435, -1000, 36477, -10685, 3024,
                               2855,  140,   -7,    15500, -14600, 6000};
}

}  // namespace

TEST(Bme280Compensation, DatasheetWorkedExample) {
  const cn::Bme280Calibration c = workedExample();
  int32_t tFine = 0;
  EXPECT_EQ(cn::compensateTemperature(519888, c, tFine), 2508);
  EXPECT_EQ(tFine, 128422);
  // The datasheet figure prints 25767236; the integer routine yields
  // 25767233 (BMP280 DS section 3.12 notes integer results may deviate).
  EXPECT_EQ(cn::compensatePressure(415148, tFine, c), 25767233u);
}

TEST(Bme280Compensation, ParsesLittleEndianBlock) {
  const std::array<uint8_t, 24> raw = {
      0x70, 0x6B, 0x43, 0x67, 0x18, 0xFC, 0x7D, 0x8E,
      0x43, 0xD6, 0xD0, 0x0B, 0x27, 0x0B, 0x8C, 0x00,
      0xF9, 0xFF, 0x8C, 0x3C, 0xF8, 0xC6, 0x70, 0x17};
  const cn::Bme280Calibration c = cn::parseBme280Calibration(raw);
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

TEST(Bme280Compensation, ZeroP1GuardReturnsZero) {
  cn::Bme280Calibration c = workedExample();
  c.p1 = 0;
  EXPECT_EQ(cn::compensatePressure(415148, 128422, c), 0u);
}
