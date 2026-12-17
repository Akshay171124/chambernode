#include "app/rtos/rtos_clock.hpp"

#include "FreeRTOS.h"
#include "pico/time.h"
#include "task.h"

namespace cn {

uint64_t RtosClock::nowUs() const { return time_us_64(); }

void RtosClock::sleepUs(uint32_t us) {
  if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) {
    busy_wait_us(us);
    return;
  }
  // 1 tick = 1 ms (configTICK_RATE_HZ 1000).
  const uint32_t ms = us / 1000u;
  const uint32_t rest = us % 1000u;
  if (ms >= 1u) vTaskDelay(pdMS_TO_TICKS(ms));
  if (rest != 0u) busy_wait_us(rest);
}

}  // namespace cn
