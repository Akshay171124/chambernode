#pragma once

#include <array>
#include <cstdint>

#include "drivers/bme280_compensation.hpp"
#include "hal/clock.hpp"
#include "hal/i2c_bus.hpp"
#include "hal/status.hpp"

namespace cn {

// Chip ID register values (BME280 datasheet section 5.4.1 p.27; BMP280
// datasheet section 4.3.1 p.24).
enum class Bme280Variant : uint8_t { Unknown = 0, Bme280 = 0x60, Bmp280 = 0x58 };

struct Bme280Reading {
  int32_t temperatureCentiC;  // 2508 = 25.08 C
  uint32_t pressurePaQ24_8;   // Pascals in Q24.8 (divide by 256)
};

// Temperature and pressure driver (humidity is not used in Phase 1). Talks to
// the bus only through I2cBus and Clock. The driver never re-initialises
// itself; the caller decides when to call init() again.
class Bme280 {
 public:
  Bme280(I2cBus& bus, Clock& clock, uint8_t address = 0x76)
      : bus_(bus), clock_(clock), address_(address) {}

  [[nodiscard]] Status init();
  [[nodiscard]] Status read(Bme280Reading& out);

  Bme280Variant variant() const { return variant_; }
  const Bme280Calibration& calibration() const { return cal_; }
  bool initialized() const { return initialized_; }

 private:
  Status readRegisters(uint8_t reg, MutableByteSpan out);
  Status writeRegister(uint8_t reg, uint8_t value);

  I2cBus& bus_;
  Clock& clock_;
  uint8_t address_;
  Bme280Variant variant_ = Bme280Variant::Unknown;
  Bme280Calibration cal_{};
  bool initialized_ = false;
};

}  // namespace cn
