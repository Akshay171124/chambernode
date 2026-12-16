#pragma once

#include <map>

#include "protocol/commands.hpp"
#include "protocol/device_services.hpp"

namespace cn {

// Scriptable DeviceServices that counts calls per command.
class FakeDeviceServices : public DeviceServices {
 public:
  SensorSample sample{};
  std::array<uint8_t, 3> flashId{};
  uint8_t pulses = 0;
  Status sensorStatus = Status::Ok;
  Status flashIdStatus = Status::Ok;
  Status selfTestStatus = Status::Ok;
  Status speedStatus = Status::Ok;
  Status recoverStatus = Status::Ok;
  uint32_t lastSpeedHz = 0;

  int calls(Cmd c) const {
    const auto it = calls_.find(static_cast<uint8_t>(c));
    return it == calls_.end() ? 0 : it->second;
  }

  Status readSensor(SensorSample& out) override {
    ++calls_[static_cast<uint8_t>(Cmd::ReadSensor)];
    out = sample;
    return sensorStatus;
  }
  Status readFlashId(std::array<uint8_t, 3>& out) override {
    ++calls_[static_cast<uint8_t>(Cmd::ReadFlashId)];
    out = flashId;
    return flashIdStatus;
  }
  Status flashSelfTest() override {
    ++calls_[static_cast<uint8_t>(Cmd::FlashSelfTest)];
    return selfTestStatus;
  }
  Status setI2cSpeed(uint32_t hz) override {
    ++calls_[static_cast<uint8_t>(Cmd::SetI2cSpeed)];
    lastSpeedHz = hz;
    return speedStatus;
  }
  Status recoverI2c(uint8_t& p) override {
    ++calls_[static_cast<uint8_t>(Cmd::I2cRecover)];
    p = pulses;
    return recoverStatus;
  }

 private:
  std::map<uint8_t, int> calls_;
};

}  // namespace cn
