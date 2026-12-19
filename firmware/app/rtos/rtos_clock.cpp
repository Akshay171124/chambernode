#include "app/rtos/rtos_clock.hpp"

#include "FreeRTOS.h"
#include "pico/time.h"
#include "task.h"
#include "util/sleep_at_least.hpp"

namespace cn {

uint64_t RtosClock::nowUs() const { return time_us_64(); }

void RtosClock::sleepUs(uint32_t us) {
  if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) {
    busy_wait_us(us);
    return;
  }
  // 1 tick = 1 ms (configTICK_RATE_HZ 1000).
  sleepAtLeastUs(
      us, [] { return static_cast<uint32_t>(time_us_64()); },
      [](uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); });
}

}  // namespace cn
