#pragma once

#include <cstdint>

#include "app/messages.hpp"
#include "app/ports.hpp"

namespace cn {

// The logic of the control task, free of any RTOS call. Phase 3 puts the
// control FSM behind tick(); Phase 2 only records how old the sensor data is.
class ControlCore {
 public:
  explicit ControlCore(MailboxReader<SensorReading>& mailbox) : mailbox_(mailbox) {}

  void tick(uint32_t nowMs);
  uint32_t ticks() const { return ticks_; }
  // Age in ms of the latest mailbox reading whose status is Ok, as of the last
  // tick (unsigned wrap-safe). It keeps growing while later readings fail. false until an Ok reading has been seen; a
  // non-Ok reading does not update it.
  bool lastAgeMs(uint32_t& out) const;

 private:
  MailboxReader<SensorReading>& mailbox_;
  uint32_t ticks_ = 0;
  uint32_t lastOkTakenAtMs_ = 0;
  uint32_t lastNowMs_ = 0;
  bool haveAge_ = false;
};

}  // namespace cn
