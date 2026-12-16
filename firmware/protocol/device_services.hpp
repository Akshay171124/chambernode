#pragma once

#include <array>
#include <cstdint>

#include "hal/status.hpp"

namespace cn {

struct SensorSample {
  int32_t temperatureCentiC = 0;
  uint32_t pressurePaQ24_8 = 0;  // Pa in Q24.8
  uint8_t variant = 0;           // chip ID: 0x60 BME280, 0x58 BMP280
};

// What the dispatcher may ask of the device. Keeps the protocol layer free of
// HAL and driver headers so it can be tested on the host with a fake.
class DeviceServices {
 public:
  virtual ~DeviceServices() = default;
  [[nodiscard]] virtual Status readSensor(SensorSample& out) = 0;
  [[nodiscard]] virtual Status readFlashId(std::array<uint8_t, 3>& out) = 0;
  [[nodiscard]] virtual Status flashSelfTest() = 0;
  [[nodiscard]] virtual Status setI2cSpeed(uint32_t hz) = 0;
  [[nodiscard]] virtual Status recoverI2c(uint8_t& pulses) = 0;
};

}  // namespace cn
