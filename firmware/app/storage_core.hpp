#pragma once

#include <cstdint>

#include "app/messages.hpp"
#include "app/ports.hpp"
#include "drivers/w25q_flash.hpp"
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

// Owner of the SPI bus: the flash. Portable; one task calls these.
class StorageCore {
 public:
  StorageCore(W25qFlash& flash, Sink<CommsMessage>& comms) : flash_(flash), comms_(comms) {}

  // Boot, after the SPI peripheral is up: flash.init() and its log line.
  void boot();
  // ReadFlashId / FlashSelfTest; any other kind replies InvalidArg.
  void handle(const Job& job);

 // Posts that were refused (sink full). A refused job result reaches the
  // host as a dispatcher Timeout, and a refused log line is lost; this
  // counter is the only trace of either.
  uint32_t droppedPosts() const { return droppedPosts_; }

 private:
  void count(bool posted) {
    if (!posted) ++droppedPosts_;
  }
  Status selfTest();

  W25qFlash& flash_;
  Sink<CommsMessage>& comms_;
  uint32_t droppedPosts_ = 0;
};

}  // namespace cn
