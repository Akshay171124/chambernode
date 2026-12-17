#pragma once

#include <map>
#include <vector>

#include "protocol/commands.hpp"
#include "protocol/device_services.hpp"

namespace cn {

// Scriptable DeviceServices. readSensor is immediate and counted; submit()
// records the job and returns `submitResult`.
class FakeDeviceServices : public DeviceServices {
 public:
  SensorSample sample{};
  Status sensorStatus = Status::Ok;
  bool submitResult = true;
  std::vector<Job> jobs;

  int calls(Cmd c) const {
    const auto it = calls_.find(static_cast<uint8_t>(c));
    return it == calls_.end() ? 0 : it->second;
  }

  Status readSensor(SensorSample& out) override {
    ++calls_[static_cast<uint8_t>(Cmd::ReadSensor)];
    out = sample;
    return sensorStatus;
  }
  bool submit(const Job& job) override {
    if (submitResult) jobs.push_back(job);
    return submitResult;
  }

 private:
  std::map<uint8_t, int> calls_;
};

}  // namespace cn
