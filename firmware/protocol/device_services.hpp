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

// A slow command handed off by the dispatcher. `token` is assigned by the
// dispatcher (8-bit counter, never 0) and comes back in the JobResult so a late
// result can be told apart from the current one.
enum class JobKind : uint8_t { ReadFlashId, FlashSelfTest, SetI2cSpeed, I2cRecover };

struct Job {
  JobKind kind;
  uint8_t token;
  uint32_t arg;  // hz for SetI2cSpeed, else 0
};

// ReadFlashId: data[0..2] = JEDEC bytes, len 3. I2cRecover: data[0] = pulses,
// len 1. Others: len 0.
struct JobResult {
  uint8_t token;
  Status status;
  uint8_t len;
  std::array<uint8_t, 4> data;
};

// What the dispatcher may ask of the device. Keeps the protocol layer free of
// HAL and driver headers so it can be tested on the host with a fake.
class DeviceServices {
 public:
  virtual ~DeviceServices() = default;
  // Immediate.
  [[nodiscard]] virtual Status readSensor(SensorSample& out) = 0;
  // Queues a slow job. false: it could not be queued (the dispatcher replies
  // Busy). The result is delivered later via Dispatcher::complete().
  [[nodiscard]] virtual bool submit(const Job& job) = 0;
};

}  // namespace cn
