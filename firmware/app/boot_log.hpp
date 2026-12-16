#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "drivers/w25q_flash.hpp"
#include "hal/status.hpp"
#include "protocol/log_frame.hpp"

namespace cn {

// Room for the longest line, "i2c recover error=NotInitialized", plus NUL.
constexpr size_t kBootLogTextSize = 40;

struct BootLogLine {
  LogLevel level = LogLevel::Info;
  std::array<char, kBootLogTextSize> text{};  // always NUL-terminated
};

// The boot log lines main.cpp sends as Log frames. The simulation boot checks
// grep the serial log for these exact texts, so they are built here, where
// the host tests can pin them, rather than inline in main.cpp.
//
// Ok:   Warn  "i2c recovered pulses=N"
// else: Error "i2c recover error=<Status>"
BootLogLine i2cRecoveryLine(Status st, uint8_t pulses);
// Ok:   Info  "bme280 id=0xNN ok"  (NN = chip ID, upper-case hex)
// else: Error "bme280 error=<Status>"
BootLogLine sensorInitLine(Status st, uint8_t chipId);
// Ok:   Info  "w25q jedec=MMTTCC ok"
// else: Error "w25q error=<Status>"
BootLogLine flashInitLine(Status st, const JedecId& id);

}  // namespace cn
