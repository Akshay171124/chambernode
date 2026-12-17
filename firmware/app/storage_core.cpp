#include "app/storage_core.hpp"

#include <array>

namespace cn {

namespace {

// Self-test data: (i * 7 + 3) & 0xFF. Only one byte (i = 36) equals the erased
// value 0xFF, so data that never reached its address (a skipped chunk, or a
// chunk that wrapped to the start of its page) fails the read-back compare.
std::array<uint8_t, kSelfTestLen> selfTestPattern() {
  std::array<uint8_t, kSelfTestLen> p{};
  for (uint32_t i = 0; i < kSelfTestLen; ++i) p[i] = static_cast<uint8_t>((i * 7 + 3) & 0xFF);
  return p;
}

}  // namespace

void StorageCore::boot() {
  const Status st = flash_.init();
  count(comms_.post(CommsMessage::fromLog(flashInitLine(st, flash_.jedecId()))));
}

Status StorageCore::selfTest() {
  // W25qFlash::init() success is a precondition of erase/program. Checking
  // the JEDEC ID every time (one 4-byte transfer) means an absent or swapped
  // chip is refused before an erase, instead of ending in a 400 ms Timeout.
  Status st = flash_.init();
  if (st != Status::Ok) return st;
  st = flash_.eraseSector(kSelfTestSector);
  if (st != Status::Ok) return st;
  const std::array<uint8_t, kSelfTestLen> pattern = selfTestPattern();
  return flash_.programVerified(kSelfTestAddr, ByteSpan(pattern));
}

void StorageCore::handle(const Job& job) {
  JobResult r{job.token, Status::Ok, 0, {}};
  switch (job.kind) {
    case JobKind::ReadFlashId: {
      JedecId id;
      r.status = flash_.readJedecId(id);
      if (r.status == Status::Ok) {
        r.data = {id.manufacturer, id.memoryType, id.capacity, 0};
        r.len = 3;
      }
      break;
    }
    case JobKind::FlashSelfTest:
      r.status = selfTest();
      break;
    default:
      r.status = Status::InvalidArg;  // not this owner's job: a routing bug
      break;
  }
  count(comms_.post(CommsMessage::fromResult(r)));
}

}  // namespace cn
