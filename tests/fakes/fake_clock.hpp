#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "hal/clock.hpp"

// Virtual time: sleepUs() never blocks, it just moves the clock and tells
// listeners (e.g. a simulated device with its own timers).
class FakeClock : public cn::Clock {
 public:
  uint64_t nowUs() const override { return now_; }
  void sleepUs(uint32_t us) override { advanceUs(us); }
  void advanceUs(uint32_t us) {
    now_ += us;
    for (auto& l : listeners_) l(us);
  }
  void onAdvance(std::function<void(uint32_t)> listener) {
    listeners_.push_back(std::move(listener));
  }

 private:
  uint64_t now_ = 0;
  std::vector<std::function<void(uint32_t)>> listeners_;
};
