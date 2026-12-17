#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "drivers/bme280.hpp"
#include "drivers/w25q_flash.hpp"
#include "hal/i2c_bus.hpp"
#include "hal/status.hpp"
#include "protocol/device_services.hpp"

namespace cn {

// Flash self-test target: the last 4 KB sector of the first 4 MiB (the whole
// chip on a W25Q32JV; a W25Q64 is used as a 4 MiB device), so it never touches
// data a later phase might keep at the bottom of the chip.
constexpr uint32_t kSelfTestSector = 0x3FF000;
// 64 bytes from 0x3FF0E0 run to 0x3FF11F, crossing the page boundary at
// 0x3FF100, so the test exercises W25qFlash::program's page split.
constexpr uint32_t kSelfTestAddr = 0x3FF0E0;
constexpr uint32_t kSelfTestLen = 64;

// The Phase 1 DeviceServices: what the dispatcher's commands do on the real
// drivers. Portable (no Pico SDK), so it is tested on the host against the
// device models.
class Phase1Services : public DeviceServices {
 public:
  Phase1Services(Bme280& bme, W25qFlash& flash, I2cBus& bus)
      : bme_(bme), flash_(flash), bus_(bus) {}

  // Interim adapter (removed when the job queue arrives): submit() runs the
  // job synchronously and keeps its result until takeResult() collects it.
  // false (could not queue) while an earlier result is still uncollected.
  [[nodiscard]] bool submit(const Job& job) override;
  [[nodiscard]] bool takeResult(JobResult& out);

  // Initialises the sensor first when it is not initialised or was marked
  // stale (a failed read or a bus recovery), so a sensor that was unplugged
  // and plugged back works again without a reboot.
  [[nodiscard]] Status readSensor(SensorSample& out) override;
  // Raw JEDEC bytes as read (FF FF FF when no chip answers).
  [[nodiscard]] Status readFlashId(std::array<uint8_t, 3>& out);
  // Checks the JEDEC ID (W25qFlash's init precondition), erases
  // kSelfTestSector, then programs and verifies the pattern at kSelfTestAddr.
  [[nodiscard]] Status flashSelfTest();
  [[nodiscard]] Status setI2cSpeed(uint32_t hz);
  // Forwards to the bus, then marks the sensor for re-init.
  [[nodiscard]] Status recoverI2c(uint8_t& pulses);

 private:
  Bme280& bme_;
  W25qFlash& flash_;
  I2cBus& bus_;
  bool sensorStale_ = false;
  bool haveResult_ = false;
  JobResult result_{};
};

}  // namespace cn
