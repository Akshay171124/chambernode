#include "app/sensor_core.hpp"

namespace cn {

void SensorCore::checkBus() {
  sda_.setInput(Pull::Up);
  scl_.setInput(Pull::Up);
  clock_.sleepUs(kPullUpSettleUs);
  if (sda_.read()) return;

  uint8_t pulses = 0;
  const Status st = bus_.recover(pulses);
  count(comms_.post(CommsMessage::fromLog(i2cRecoveryLine(st, pulses))));
}

void SensorCore::initSensor() {
  const Status st = bme_.init();
  count(comms_.post(CommsMessage::fromLog(sensorInitLine(st, static_cast<uint8_t>(bme_.variant())))));
}

Status SensorCore::readSensor(SensorSample& out) {
  // Lazy (re)init: Bme280 never re-initialises itself. A replugged chip has
  // been power-cycled, so its state and calibration must be loaded again.
  if (stale_ || !bme_.initialized()) {
    const Status st = bme_.init();
    if (st != Status::Ok) return st;
    stale_ = false;
  }
  Bme280Reading r{};
  const Status st = bme_.read(r);
  if (st != Status::Ok) {
    // The driver still believes it is initialised; force init() next time.
    stale_ = true;
    return st;
  }
  out.temperatureCentiC = r.temperatureCentiC;
  out.pressurePaQ24_8 = r.pressurePaQ24_8;
  out.variant = static_cast<uint8_t>(bme_.variant());
  return Status::Ok;
}

void SensorCore::sample(uint32_t nowMs) {
  SensorReading reading;
  reading.status = readSensor(reading.sample);
  reading.takenAtMs = nowMs;
  // The real mailbox overwrites (xQueueOverwrite), so post() cannot fail
  // there; a port that can fail is counted like the comms posts.
  count(mailbox_.post(reading));
}

void SensorCore::handle(const Job& job) {
  JobResult r{job.token, Status::Ok, 0, {}};
  switch (job.kind) {
    case JobKind::SetI2cSpeed:
      r.status = bus_.setFrequency(job.arg);
      break;
    case JobKind::I2cRecover: {
      uint8_t pulses = 0;
      r.status = bus_.recover(pulses);
      r.data[0] = pulses;
      r.len = 1;
      // Recovery clocks the bus outside any transaction the sensor expects.
      // Start it from a known state whether or not the recovery worked.
      stale_ = true;
      break;
    }
    default:
      r.status = Status::InvalidArg;  // not this owner's job: a routing bug
      break;
  }
  count(comms_.post(CommsMessage::fromResult(r)));
}

}  // namespace cn
