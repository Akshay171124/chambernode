#pragma once

#include <cstdint>

#include "hal/gpio.hpp"

namespace cn {

// One RP2040 pin under software (SIO) control.
class Rp2040Gpio : public Gpio {
 public:
  explicit Rp2040Gpio(uint8_t pin) : pin_(pin) {}

  // Hands the pin to SIO as an input with the output latch at 0 (gpio_init).
  // Drives nothing, so it cannot create an edge. Pulls are pad settings and
  // are left as they were.
  void init();

  // gpio_put, then gpio_set_dir(out): latch first, enable the driver second,
  // so the pin never drives a stale level (see Gpio::setOutput).
  void setOutput(bool level) override;
  // gpio_set_dir(in), then the pull.
  void setInput(Pull pull) override;
  bool read() const override;

  uint8_t pin() const { return pin_; }

 private:
  uint8_t pin_;
};

}  // namespace cn
