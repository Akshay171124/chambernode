#pragma once

#include <cstdint>
#include <vector>

#include "fake_clock.hpp"
#include "fake_spi_bus.hpp"
#include "w25q/w25q_model.h"

// The W25Q32JV C model as a FakeSpiDevice; BUSY advances with the FakeClock.
class W25qFakeDevice : public FakeSpiDevice {
 public:
  static constexpr uint32_t kSize = 4u * 1024u * 1024u;

  explicit W25qFakeDevice(FakeClock& clock, uint8_t manufacturer = 0xEF,
                          uint8_t type = 0x40, uint8_t capacity = 0x16)
      : mem_(kSize) {
    w25q_model_init(&model_, mem_.data(), kSize, manufacturer, type, capacity);
    clock.onAdvance([this](uint32_t us) { w25q_model_advance_us(&model_, us); });
  }
  W25qFakeDevice(const W25qFakeDevice&) = delete;
  W25qFakeDevice& operator=(const W25qFakeDevice&) = delete;

  void select() override { w25q_model_cs_low(&model_); }
  uint8_t exchange(uint8_t mosi) override {
    const uint8_t miso = w25q_model_next_miso(&model_);
    w25q_model_on_mosi(&model_, mosi);
    return miso;
  }
  void deselect() override { w25q_model_cs_high(&model_); }

  // Sets WEL through the model's public API (a real WREN transaction), then
  // makes BUSY stick: the state of a chip that accepted a write enable and
  // never finishes. (WREN is ignored while busy, so the order matters.)
  void armWelThenStick() {
    w25q_model_cs_low(&model_);
    w25q_model_on_mosi(&model_, 0x06);
    w25q_model_cs_high(&model_);
    w25q_model_set_stuck_busy(&model_, true);
  }

  w25q_model_t& model() { return model_; }
  std::vector<uint8_t>& memory() { return mem_; }

 private:
  std::vector<uint8_t> mem_;
  w25q_model_t model_;
};
