#include "drivers/w25q_flash.hpp"

namespace cn {

namespace {

// Instruction codes: datasheet Table 1, section 8.1.2 p.22.
constexpr uint8_t kCmdWriteEnable = 0x06;
constexpr uint8_t kCmdReadStatus1 = 0x05;
constexpr uint8_t kCmdRead = 0x03;
constexpr uint8_t kCmdPageProgram = 0x02;
constexpr uint8_t kCmdSectorErase = 0x20;
constexpr uint8_t kCmdJedecId = 0x9F;

// SR1 bits: section 7.1 p.13.
constexpr uint8_t kSr1Busy = 0x01;
constexpr uint8_t kSr1Wel = 0x02;

constexpr uint8_t kWinbondManufacturer = 0xEF;  // section 8.1.1 p.21
constexpr uint8_t kMemoryType = 0x40;           // W25Q32JV (IQ/JQ)
// Capacity byte: 0x16 is the W25Q32 (4 MiB). 0x17 is the W25Q64 (8 MiB), which
// is accepted and used as a 4 MiB device: the upper half stays unused, so
// nothing can alias. Anything smaller would alias and is rejected.
constexpr uint8_t kCapacityCode32 = 0x16;
constexpr uint8_t kCapacityCode64 = 0x17;

// Timeouts use the MAXIMUM values (AC section 9.6 p.64-65), not typical:
// tPP max 3 ms, tSE (4 KB) max 400 ms.
constexpr uint32_t kProgramTimeoutUs = 3000;
constexpr uint32_t kProgramPollUs = 50;
constexpr uint32_t kEraseTimeoutUs = 400000;
constexpr uint32_t kErasePollUs = 1000;

// READ (03h) ignores MOSI after the address. 0xFF is the idle-high level, so
// the data line is not toggled needlessly.
constexpr uint8_t kReadFill = 0xFF;

constexpr size_t kVerifyChunk = 64;

// Releases CS on every exit path.
class CsWindow {
 public:
  explicit CsWindow(SpiBus& s) : s_(s) { s_.select(); }
  ~CsWindow() { s_.deselect(); }
  CsWindow(const CsWindow&) = delete;
  CsWindow& operator=(const CsWindow&) = delete;

 private:
  SpiBus& s_;
};

void addressBytes(uint8_t opcode, uint32_t addr, uint8_t (&hdr)[4]) {
  hdr[0] = opcode;
  hdr[1] = static_cast<uint8_t>(addr >> 16);
  hdr[2] = static_cast<uint8_t>(addr >> 8);
  hdr[3] = static_cast<uint8_t>(addr);
}

}  // namespace

Status W25qFlash::command(uint8_t opcode) {
  CsWindow cs(spi_);
  const uint8_t tx[1] = {opcode};
  return spi_.write(ByteSpan(tx));
}

Status W25qFlash::readJedecId(JedecId& out) {
  CsWindow cs(spi_);
  const uint8_t tx[4] = {kCmdJedecId, 0, 0, 0};
  uint8_t rx[4] = {};
  const Status s = spi_.transfer(ByteSpan(tx), MutableByteSpan(rx));
  if (s != Status::Ok) return s;
  out.manufacturer = rx[1];
  out.memoryType = rx[2];
  out.capacity = rx[3];
  return Status::Ok;
}

Status W25qFlash::init() {
  JedecId id;
  const Status s = readJedecId(id);
  if (s != Status::Ok) return s;
  id_ = id;
  // Full ID, not just the maker: capacity is fixed at 4 MiB, so a smaller
  // Winbond part (e.g. W25Q16, EF 40 15) would silently alias addresses.
  // Larger parts (W25Q64, EF 40 17) cannot alias and are accepted.
  if (id.manufacturer != kWinbondManufacturer || id.memoryType != kMemoryType ||
      (id.capacity != kCapacityCode32 && id.capacity != kCapacityCode64)) {
    return Status::WrongDevice;
  }
  return Status::Ok;
}

Status W25qFlash::readStatus1(uint8_t& out) {
  CsWindow cs(spi_);
  const uint8_t tx[2] = {kCmdReadStatus1, 0x00};
  uint8_t rx[2] = {};
  const Status s = spi_.transfer(ByteSpan(tx), MutableByteSpan(rx));
  if (s != Status::Ok) return s;
  out = rx[1];
  return Status::Ok;
}

Status W25qFlash::read(uint32_t addr, MutableByteSpan out) {
  if (out.size == 0) return Status::Ok;
  if (addr >= kCapacityBytes || out.size > kCapacityBytes - addr) return Status::InvalidArg;
  CsWindow cs(spi_);
  uint8_t hdr[4];
  addressBytes(kCmdRead, addr, hdr);
  Status s = spi_.write(ByteSpan(hdr));
  if (s != Status::Ok) return s;
  return spi_.read(out, kReadFill);
}

Status W25qFlash::writeEnable() {
  Status s = command(kCmdWriteEnable);
  if (s != Status::Ok) return s;
  // No ACK on SPI: confirm the chip really latched WEL.
  uint8_t sr1 = 0;
  s = readStatus1(sr1);
  if (s != Status::Ok) return s;
  return (sr1 & kSr1Wel) ? Status::Ok : Status::BusError;
}

Status W25qFlash::waitReady(uint32_t timeoutUs, uint32_t pollIntervalUs) {
  const uint64_t start = clock_.nowUs();
  for (;;) {
    uint8_t sr1 = 0;
    const Status s = readStatus1(sr1);
    if (s != Status::Ok) return s;
    ++lastBusyPolls_;
    if ((sr1 & kSr1Busy) == 0) return Status::Ok;
    if (clock_.nowUs() - start >= timeoutUs) return Status::Timeout;
    clock_.sleepUs(pollIntervalUs);
  }
}

Status W25qFlash::eraseSector(uint32_t addr) {
  if (addr % kSectorSize != 0 || addr >= kCapacityBytes) return Status::InvalidArg;
  lastBusyPolls_ = 0;
  Status s = writeEnable();
  if (s != Status::Ok) return s;
  {
    CsWindow cs(spi_);
    uint8_t hdr[4];
    addressBytes(kCmdSectorErase, addr, hdr);
    s = spi_.write(ByteSpan(hdr));
  }
  if (s != Status::Ok) return s;
  return waitReady(kEraseTimeoutUs, kErasePollUs);
}

Status W25qFlash::programChunk(uint32_t addr, ByteSpan data) {
  lastBusyPolls_ = 0;
  Status s = writeEnable();
  if (s != Status::Ok) return s;
  {
    CsWindow cs(spi_);
    uint8_t hdr[4];
    addressBytes(kCmdPageProgram, addr, hdr);
    s = spi_.write(ByteSpan(hdr));
    if (s == Status::Ok) s = spi_.write(data);
  }
  if (s != Status::Ok) return s;
  return waitReady(kProgramTimeoutUs, kProgramPollUs);
}

Status W25qFlash::program(uint32_t addr, ByteSpan data) {
  if (data.size == 0) return Status::Ok;
  if (addr >= kCapacityBytes || data.size > kCapacityBytes - addr) return Status::InvalidArg;
  size_t done = 0;
  while (done < data.size) {
    const uint32_t a = addr + static_cast<uint32_t>(done);
    const size_t room = kPageSize - (a % kPageSize);
    const size_t n = (data.size - done < room) ? data.size - done : room;
    const Status s = programChunk(a, data.subspan(done, n));
    if (s != Status::Ok) return s;
    done += n;
  }
  return Status::Ok;
}

Status W25qFlash::programVerified(uint32_t addr, ByteSpan data) {
  Status s = program(addr, data);
  if (s != Status::Ok) return s;
  uint8_t buf[kVerifyChunk];
  size_t done = 0;
  while (done < data.size) {
    const size_t n = (data.size - done < kVerifyChunk) ? data.size - done : kVerifyChunk;
    s = read(addr + static_cast<uint32_t>(done), MutableByteSpan(buf, n));
    if (s != Status::Ok) return s;
    for (size_t i = 0; i < n; ++i) {
      if (buf[i] != data[done + i]) return Status::VerifyFailed;
    }
    done += n;
  }
  return Status::Ok;
}

}  // namespace cn
