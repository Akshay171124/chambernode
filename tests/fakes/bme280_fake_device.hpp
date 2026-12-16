#pragma once

#include <cstdint>

#include "bme280/bme280_model.h"
#include "fake_clock.hpp"
#include "fake_i2c_bus.hpp"

// A FakeI2cDevice backed by the datasheet-derived C model. The model's timers
// advance whenever the FakeClock does.
class Bme280FakeDevice : public FakeI2cDevice {
 public:
  explicit Bme280FakeDevice(FakeClock& clock, uint8_t chipId = 0x60) {
    bme280_model_init(&model_, chipId);
    clock.onAdvance([this](uint32_t us) { bme280_model_advance_us(&model_, us); });
  }

  bme280_model_t& model() { return model_; }

  bool connect(uint8_t addr, bool read) override {
    return bme280_model_i2c_connect(&model_, addr, read);
  }
  bool write(uint8_t byte) override { return bme280_model_i2c_write(&model_, byte); }
  uint8_t read() override { return bme280_model_i2c_read(&model_); }
  void stop() override { bme280_model_i2c_stop(&model_); }

 private:
  bme280_model_t model_{};
};
