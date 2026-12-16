#pragma once

#include <cstdint>

#include "hal/clock.hpp"
#include "hal/span.hpp"
#include "hal/spi_bus.hpp"
#include "hal/status.hpp"

namespace cn {

struct JedecId {
  uint8_t manufacturer = 0;
  uint8_t memoryType = 0;
  uint8_t capacity = 0;
};

// Winbond W25Q32JV (4 MiB) over SPI mode 0. Datasheet rev K section numbers
// are in the comments of the .cpp. SPI has no acknowledge, so the driver
// proves things itself: the JEDEC ID proves a chip answers (init), the WEL
// bit proves a write was enabled (every program/erase), and programVerified
// reads the data back to prove the cells took it.
//
// Targets the W25Q32JV only (JEDEC EF 40 16, 4 MiB).
//
// Call init() first and treat its success as a precondition. An absent chip
// reads as all 0xFF, which looks exactly like erased flash, and program/erase
// on it end in Timeout.
class W25qFlash {
 public:
  static constexpr uint32_t kPageSize = 256;
  static constexpr uint32_t kSectorSize = 4096;
  static constexpr uint32_t kCapacityBytes = 4u * 1024u * 1024u;

  W25qFlash(SpiBus& spi, Clock& clock) : spi_(spi), clock_(clock) {}

  // Reads the JEDEC ID in one CS window; anything but EF 40 16 (including an
  // absent chip, which reads FF FF FF) is WrongDevice. Returns before any
  // status polling, so it cannot hang on a missing chip.
  [[nodiscard]] Status init();
  [[nodiscard]] Status readJedecId(JedecId& out);
  [[nodiscard]] Status readStatus1(uint8_t& out);
  [[nodiscard]] Status read(uint32_t addr, MutableByteSpan out);
  // addr must be a multiple of kSectorSize and inside the chip, else
  // InvalidArg with no SPI traffic.
  [[nodiscard]] Status eraseSector(uint32_t addr);
  // Splits at 256-byte page boundaries (one WREN + PP + poll per chunk) so
  // the chip never wraps inside a page. Empty data is Ok with no traffic.
  [[nodiscard]] Status program(uint32_t addr, ByteSpan data);
  // program(), then read back and compare: VerifyFailed on mismatch.
  [[nodiscard]] Status programVerified(uint32_t addr, ByteSpan data);

  const JedecId& jedecId() const { return id_; }
  // Status polls issued by the most recent program chunk or erase.
  uint32_t lastBusyPolls() const { return lastBusyPolls_; }

 private:
  [[nodiscard]] Status command(uint8_t opcode);
  [[nodiscard]] Status writeEnable();
  [[nodiscard]] Status waitReady(uint32_t timeoutUs, uint32_t pollIntervalUs);
  [[nodiscard]] Status programChunk(uint32_t addr, ByteSpan data);

  SpiBus& spi_;
  Clock& clock_;
  JedecId id_;
  uint32_t lastBusyPolls_ = 0;
};

}  // namespace cn
