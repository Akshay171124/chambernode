#include "app/control_core.hpp"

namespace cn {

void ControlCore::tick(uint32_t nowMs) {
  ++ticks_;
  lastNowMs_ = nowMs;
  SensorReading r;
  if (mailbox_.peek(r) && r.status == Status::Ok) {
    lastOkTakenAtMs_ = r.takenAtMs;
    haveAge_ = true;
  }
}

bool ControlCore::lastAgeMs(uint32_t& out) const {
  if (!haveAge_) return false;
  out = lastNowMs_ - lastOkTakenAtMs_;
  return true;
}

}  // namespace cn
