#include "app/phase1_services.hpp"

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

Status Phase1Services::readSensor(SensorSample& out) {
  // Lazy (re)init. Bme280 never re-initialises itself; this is the caller
  // that decides. A replugged chip has been power-cycled, so its soft-reset
  // state and calibration have to be loaded again.
  if (sensorStale_ || !bme_.initialized()) {
    const Status st = bme_.init();
    if (st != Status::Ok) return st;
    sensorStale_ = false;
  }

  Bme280Reading r{};
  const Status st = bme_.read(r);
  if (st != Status::Ok) {
    // The driver still believes it is initialised; force init() next time.
    sensorStale_ = true;
    return st;
  }
  out.temperatureCentiC = r.temperatureCentiC;
  out.pressurePaQ24_8 = r.pressurePaQ24_8;
  out.variant = static_cast<uint8_t>(bme_.variant());
  return Status::Ok;
}

Status Phase1Services::readFlashId(std::array<uint8_t, 3>& out) {
  JedecId id;
  const Status st = flash_.readJedecId(id);
  if (st != Status::Ok) return st;
  out = {id.manufacturer, id.memoryType, id.capacity};
  return Status::Ok;
}

Status Phase1Services::flashSelfTest() {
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

Status Phase1Services::setI2cSpeed(uint32_t hz) { return bus_.setFrequency(hz); }

Status Phase1Services::recoverI2c(uint8_t& pulses) {
  const Status st = bus_.recover(pulses);
  // Recovery clocks the bus outside any transaction the sensor expects, and
  // it runs because something went wrong. Start the sensor from a known state
  // whether or not the recovery worked.
  sensorStale_ = true;
  return st;
}

}  // namespace cn
