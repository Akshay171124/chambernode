#pragma once

#include <cstdint>

namespace cn {

enum class Pull : uint8_t { None, Up };

class Gpio {
 public:
  virtual ~Gpio() = default;
  // Implementations MUST latch `level` into the output register first and only
  // then enable the output driver. The other order drives whatever level the
  // pin last held (low after reset) for a moment: in a simulated (Wokwi) spike
  // gpio_init() followed by gpio_put(cs, 1) drove CS low for about 16 ns,
  // which a flash would see as a chip select.
  virtual void setOutput(bool level) = 0;
  // Release the driver; the line is then driven only by the pull and the bus.
  virtual void setInput(Pull pull) = 0;
  virtual bool read() const = 0;
};

}  // namespace cn
