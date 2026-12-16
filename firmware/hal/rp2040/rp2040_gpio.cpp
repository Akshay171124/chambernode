#include "hal/rp2040/rp2040_gpio.hpp"

#include "hardware/gpio.h"

namespace cn {

void Rp2040Gpio::init() { gpio_init(pin_); }

void Rp2040Gpio::setOutput(bool level) {
  gpio_put(pin_, level);
  gpio_set_dir(pin_, GPIO_OUT);
}

void Rp2040Gpio::setInput(Pull pull) {
  gpio_set_dir(pin_, GPIO_IN);
  if (pull == Pull::Up) {
    gpio_pull_up(pin_);
  } else {
    gpio_disable_pulls(pin_);
  }
}

bool Rp2040Gpio::read() const { return gpio_get(pin_); }

}  // namespace cn
