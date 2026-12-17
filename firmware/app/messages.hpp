#pragma once

#include <cstdint>

#include "app/boot_log.hpp"
#include "hal/status.hpp"
#include "protocol/device_services.hpp"

namespace cn {

// The latest periodic sensor read. `status` is the real outcome of the read;
// `sample` is only meaningful when it is Ok.
struct SensorReading {
  SensorSample sample;
  Status status = Status::NotInitialized;
  uint32_t takenAtMs = 0;
};

// What the bus owners send to the comms task: a finished job or a log line.
struct CommsMessage {
  enum class Kind : uint8_t { JobResult, Log } kind = Kind::Log;
  JobResult result{};  // Kind::JobResult
  BootLogLine log{};   // Kind::Log

  static CommsMessage fromResult(const JobResult& r) {
    CommsMessage m;
    m.kind = Kind::JobResult;
    m.result = r;
    return m;
  }
  static CommsMessage fromLog(const BootLogLine& l) {
    CommsMessage m;
    m.kind = Kind::Log;
    m.log = l;
    return m;
  }
};

}  // namespace cn
