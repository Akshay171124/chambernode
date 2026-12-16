#pragma once

#include <cstdint>

namespace cn {

class Clock {
 public:
  virtual ~Clock() = default;
  virtual uint64_t nowUs() const = 0;
  virtual void sleepUs(uint32_t us) = 0;
};

}  // namespace cn
