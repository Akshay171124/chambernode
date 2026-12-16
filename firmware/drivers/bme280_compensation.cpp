#include "drivers/bme280_compensation.hpp"

#include <cstddef>

namespace cn {

namespace {

uint16_t le16(const std::array<uint8_t, 24>& raw, std::size_t at) {
  return static_cast<uint16_t>(raw[at] | (raw[at + 1] << 8));
}

int16_t le16s(const std::array<uint8_t, 24>& raw, std::size_t at) {
  return static_cast<int16_t>(le16(raw, at));
}

}  // namespace

Bme280Calibration parseBme280Calibration(const std::array<uint8_t, 24>& raw) {
  Bme280Calibration c{};
  c.t1 = le16(raw, 0);
  c.t2 = le16s(raw, 2);
  c.t3 = le16s(raw, 4);
  c.p1 = le16(raw, 6);
  c.p2 = le16s(raw, 8);
  c.p3 = le16s(raw, 10);
  c.p4 = le16s(raw, 12);
  c.p5 = le16s(raw, 14);
  c.p6 = le16s(raw, 16);
  c.p7 = le16s(raw, 18);
  c.p8 = le16s(raw, 20);
  c.p9 = le16s(raw, 22);
  return c;
}

// Datasheet 4.2.3 BME280_compensate_T_int32. Right shifts of negative values
// are arithmetic shifts, as the datasheet assumes.
int32_t compensateTemperature(int32_t adcT, const Bme280Calibration& cal, int32_t& tFine) {
  const int32_t t1 = cal.t1;
  const int32_t coarse = ((adcT >> 3) - (t1 * 2)) * static_cast<int32_t>(cal.t2) >> 11;
  const int32_t delta = (adcT >> 4) - t1;
  const int32_t fine = ((delta * delta) >> 12) * static_cast<int32_t>(cal.t3) >> 14;
  tFine = coarse + fine;
  return (tFine * 5 + 128) >> 8;
}

// Datasheet 4.2.3 BME280_compensate_P_int64. The datasheet's left shifts of
// possibly-negative terms are written as multiplications by the same power of
// two: identical result, no undefined behaviour in C++17.
uint32_t compensatePressure(int32_t adcP, int32_t tFine, const Bme280Calibration& cal) {
  const int64_t dt = static_cast<int64_t>(tFine) - 128000;
  const int64_t dtSq = dt * dt;

  // Offset term (datasheet var2) and sensitivity term (datasheet var1).
  const int64_t offset = dtSq * cal.p6 + dt * cal.p5 * (int64_t{1} << 17) +
                         static_cast<int64_t>(cal.p4) * (int64_t{1} << 35);
  const int64_t sensitivityRaw = ((dtSq * cal.p3) >> 8) + dt * cal.p2 * (int64_t{1} << 12);
  const int64_t sensitivity = ((((int64_t{1} << 47) + sensitivityRaw)) * cal.p1) >> 33;
  if (sensitivity == 0) {
    return 0;  // avoid division by zero, per datasheet
  }

  int64_t p = 1048576 - static_cast<int64_t>(adcP);
  p = ((p * (int64_t{1} << 31) - offset) * 3125) / sensitivity;
  const int64_t curve9 = (static_cast<int64_t>(cal.p9) * (p >> 13) * (p >> 13)) >> 25;
  const int64_t curve8 = (static_cast<int64_t>(cal.p8) * p) >> 19;
  p = ((p + curve9 + curve8) >> 8) + static_cast<int64_t>(cal.p7) * 16;
  return static_cast<uint32_t>(p);
}

}  // namespace cn
