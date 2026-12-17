#include "trace.h"

#include "hardware/structs/sio.h"

void cn_trace_switched_in(uint32_t pin) {
  if (pin == 0u) {
    return;
  }
  sio_hw->gpio_set = 1u << pin;
}

void cn_trace_switched_out(uint32_t pin) {
  if (pin == 0u) {
    return;
  }
  sio_hw->gpio_clr = 1u << pin;
}
