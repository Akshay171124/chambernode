#pragma once

#include "app/messages.hpp"
#include "app/ports.hpp"
#include "protocol/device_services.hpp"

namespace cn {

// DeviceServices for the comms task: it owns no bus. readSensor() answers from
// the latest periodic reading, and submit() hands the job to the task that owns
// the bus. A refused post makes submit() return false, so the dispatcher
// replies Busy: nothing is dropped silently.
class CommsServices : public DeviceServices {
 public:
  CommsServices(MailboxReader<SensorReading>& mailbox, Sink<Job>& sensorJobs, Sink<Job>& storageJobs)
      : mailbox_(mailbox), sensorJobs_(sensorJobs), storageJobs_(storageJobs) {}

  // NotInitialized before the first periodic read; otherwise the status of
  // the latest read (the sample is only filled when that is Ok).
  [[nodiscard]] Status readSensor(SensorSample& out) override;
  // ReadFlashId, FlashSelfTest -> storage; SetI2cSpeed, I2cRecover -> sensor.
  [[nodiscard]] bool submit(const Job& job) override;

 private:
  MailboxReader<SensorReading>& mailbox_;
  Sink<Job>& sensorJobs_;
  Sink<Job>& storageJobs_;
};

}  // namespace cn
