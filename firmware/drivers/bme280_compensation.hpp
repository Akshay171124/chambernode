#pragma once

#include <array>
#include <cstdint>

namespace cn {

// Trimming parameters from NVM registers 0x88..0x9F (BME280 datasheet
// section 4.2.2, Table 16 p.24). Humidity coefficients are not used in Phase 1.
struct Bme280Calibration {
  uint16_t t1;
  int16_t t2, t3;
  uint16_t p1;
  int16_t p2, p3, p4, p5, p6, p7, p8, p9;
};

// Each coefficient is stored LSB first (Table 16): raw[0] = dig_T1 LSB (0x88).
Bme280Calibration parseBme280Calibration(const std::array<uint8_t, 24>& raw);

// Integer compensation from section 4.2.3 p.25. Temperature is centi-degrees C
// (2508 = 25.08 C). `tFine` is the shared intermediate the pressure routine
// needs.
int32_t compensateTemperature(int32_t adcT, const Bme280Calibration& cal, int32_t& tFine);

// Q24.8 Pascals (divide by 256). Returns 0 when the datasheet's `var1 == 0`
// guard trips (only possible with a corrupt dig_P1).
uint32_t compensatePressure(int32_t adcP, int32_t tFine, const Bme280Calibration& cal);

}  // namespace cn
