#include "app/comms_services.hpp"

namespace cn {

Status CommsServices::readSensor(SensorSample& out) {
  SensorReading r;
  if (!mailbox_.peek(r)) return Status::NotInitialized;
  if (r.status != Status::Ok) return r.status;
  out = r.sample;
  return Status::Ok;
}

bool CommsServices::submit(const Job& job) {
  switch (job.kind) {
    case JobKind::ReadFlashId:
    case JobKind::FlashSelfTest:
      return storageJobs_.post(job);
    case JobKind::SetI2cSpeed:
    case JobKind::I2cRecover:
      return sensorJobs_.post(job);
  }
  return false;  // unknown kind: refuse, the host gets Busy
}

}  // namespace cn
