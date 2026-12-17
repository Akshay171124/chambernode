#include "app/control_core.hpp"

namespace cn {

void ControlCore::tick(uint32_t nowMs) {
  ++ticks_;
  SensorReading r;
  if (mailbox_.peek(r) && r.status == Status::Ok) {
    ageMs_ = nowMs - r.takenAtMs;
    haveAge_ = true;
  }
}

bool ControlCore::lastAgeMs(uint32_t& out) const {
  if (!haveAge_) return false;
  out = ageMs_;
  return true;
}

}  // namespace cn
