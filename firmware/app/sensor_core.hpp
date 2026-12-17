#pragma once

#include <cstdint>

#include "app/messages.hpp"
#include "app/ports.hpp"
#include "drivers/bme280.hpp"
#include "hal/clock.hpp"
#include "hal/gpio.hpp"
#include "hal/i2c_bus.hpp"
#include "protocol/device_services.hpp"

namespace cn {

// SDA pull-up settle time before the boot bus check reads the line.
constexpr uint32_t kPullUpSettleUs = 100;

// Owner of the I2C bus: the sensor, bus speed and bus recovery. Portable (no
// RTOS, no Pico SDK); one task calls these, so nothing here is locked.
class SensorCore {
 public:
  SensorCore(Bme280& bme, I2cBus& bus, Gpio& sda, Gpio& scl, Clock& clock,
             Sink<SensorReading>& mailbox, Sink<CommsMessage>& comms)
      : bme_(bme), bus_(bus), sda_(sda), scl_(scl), clock_(clock), mailbox_(mailbox),
        comms_(comms) {}

  // Boot, before the I2C peripheral owns the pins (the caller has already
  // initialised both pins as GPIOs): SCL stays an undriven input so the
  // recovery's clocks are the only SCL edges. Recovers and logs only when SDA
  // reads low.
  void checkBus();
  // Boot, after the I2C peripheral is up: bme.init() and its log line.
  void initSensor();
  // One periodic read. Always posts a reading: Ok, or the failure's Status.
  void sample(uint32_t nowMs);
  // SetI2cSpeed / I2cRecover; any other kind replies InvalidArg.
  void handle(const Job& job);

 // Posts that were refused (sink full). A refused job result reaches the
  // host as a dispatcher Timeout, and a refused log line is lost; this
  // counter is the only trace of either.
  uint32_t droppedPosts() const { return droppedPosts_; }

 private:
  void count(bool posted) {
    if (!posted) ++droppedPosts_;
  }
  Status readSensor(SensorSample& out);

  Bme280& bme_;
  I2cBus& bus_;
  Gpio& sda_;
  Gpio& scl_;
  Clock& clock_;
  Sink<SensorReading>& mailbox_;
  Sink<CommsMessage>& comms_;
  bool stale_ = false;
  uint32_t droppedPosts_ = 0;
};

}  // namespace cn
