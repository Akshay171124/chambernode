#include "drivers/bme280.hpp"

namespace cn {

namespace {

// Register map: BME280 datasheet section 5.3 p.26.
constexpr uint8_t kRegCalib00 = 0x88;  // calibration 0x88..0x9F, Table 16 p.24
constexpr uint8_t kRegId = 0xD0;       // section 5.4.1 p.27
constexpr uint8_t kRegReset = 0xE0;    // section 5.4.2 p.27
constexpr uint8_t kRegStatus = 0xF3;   // Table 21 p.28
constexpr uint8_t kRegCtrlMeas = 0xF4; // Tables 22-25 p.29
constexpr uint8_t kRegPressMsb = 0xF7; // Tables 29/30 p.31

constexpr uint8_t kResetValue = 0xB6;        // only 0xB6 resets (section 5.4.2 p.27)
constexpr uint8_t kStatusMeasuring = 1u << 3;  // Table 21 p.28
constexpr uint8_t kStatusImUpdate = 1u << 0;   // Table 21 p.28

// osrs_t = x1 (001), osrs_p = x1 (001), mode = forced (01):
// 001 001 01 = 0x25 (Tables 22-25 p.29). Humidity is left skipped; ctrl_hum
// (0xF2) resets to 0 = skipped.
constexpr uint8_t kCtrlMeasForcedX1 = 0x25;

// t_startup max 2 ms, "2 ms used as wait time for soft reset" (Table 1 p.8,
// section 10.3.3 p.55).
constexpr uint32_t kStartupUs = 2000;
// t_measure for T x1, P x1, H skipped: typ 5.5 ms, max 6.425 ms (Appendix
// section 9.1 p.51). We wait the max so the first status poll normally finds
// the conversion finished; the polling loop below covers the rest.
constexpr uint32_t kMeasureMaxUs = 6425;

// The timeouts count poll iterations (1 ms sleeps), so on real hardware the
// wall time is longer by the bus transaction time of each poll.
constexpr uint32_t kPollIntervalUs = 1000;
constexpr uint32_t kImUpdateTimeoutUs = 10000;
constexpr uint32_t kMeasureTimeoutUs = 50000;

uint32_t raw20(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 12) | (static_cast<uint32_t>(p[1]) << 4) |
         (static_cast<uint32_t>(p[2]) >> 4);
}

}  // namespace

// Write the register address, then a REPEATED START (no STOP), then read with
// the chip's address auto-increment (section 6.2.2 p.33: "register byte, then
// STOP or repeated START, then read"). Using one writeRead keeps the register
// pointer and the read in a single bus transaction.
Status Bme280::readRegisters(uint8_t reg, MutableByteSpan out) {
  const uint8_t tx[1] = {reg};
  return bus_.writeRead(address_, ByteSpan(tx, 1), out);
}

// Writes are (register, data) pairs, not auto-incremented (section 6.2.1 p.32).
Status Bme280::writeRegister(uint8_t reg, uint8_t value) {
  const uint8_t tx[2] = {reg, value};
  return bus_.write(address_, ByteSpan(tx, 2));
}

Status Bme280::init() {
  initialized_ = false;
  variant_ = Bme280Variant::Unknown;

  uint8_t id = 0;
  Status st = readRegisters(kRegId, MutableByteSpan(&id, 1));
  if (st != Status::Ok) return st;
  Bme280Variant variant;
  if (id == static_cast<uint8_t>(Bme280Variant::Bme280)) {
    variant = Bme280Variant::Bme280;
  } else if (id == static_cast<uint8_t>(Bme280Variant::Bmp280)) {
    variant = Bme280Variant::Bmp280;
  } else {
    return Status::WrongDevice;
  }

  st = writeRegister(kRegReset, kResetValue);
  if (st != Status::Ok) return st;
  clock_.sleepUs(kStartupUs);

  // im_update is set while the NVM calibration is copied to the registers
  // (Table 21 p.28); wait for it to clear before reading calibration.
  uint32_t waitedUs = 0;
  for (;;) {
    uint8_t status = 0;
    st = readRegisters(kRegStatus, MutableByteSpan(&status, 1));
    if (st != Status::Ok) return st;
    if ((status & kStatusImUpdate) == 0) break;
    if (waitedUs >= kImUpdateTimeoutUs) return Status::Timeout;
    clock_.sleepUs(kPollIntervalUs);
    waitedUs += kPollIntervalUs;
  }

  std::array<uint8_t, 24> raw{};
  st = readRegisters(kRegCalib00, MutableByteSpan(raw));
  if (st != Status::Ok) return st;
  cal_ = parseBme280Calibration(raw);

  variant_ = variant;
  initialized_ = true;
  return Status::Ok;
}

Status Bme280::read(Bme280Reading& out) {
  if (!initialized_) return Status::NotInitialized;

  // Forced mode: one conversion per write, then the chip returns to sleep
  // (section 3.3.2 p.15), so it draws no current between samples.
  Status st = writeRegister(kRegCtrlMeas, kCtrlMeasForcedX1);
  if (st != Status::Ok) return st;
  clock_.sleepUs(kMeasureMaxUs);

  uint32_t waitedUs = 0;
  for (;;) {
    uint8_t status = 0;
    st = readRegisters(kRegStatus, MutableByteSpan(&status, 1));
    if (st != Status::Ok) return st;
    if ((status & kStatusMeasuring) == 0) break;
    if (waitedUs >= kMeasureTimeoutUs) return Status::Timeout;
    clock_.sleepUs(kPollIntervalUs);
    waitedUs += kPollIntervalUs;
  }

  // Burst-read 0xF7..0xFC in one transaction so all six bytes come from the
  // same shadowed sample (section 4.1 p.23).
  std::array<uint8_t, 6> data{};
  st = readRegisters(kRegPressMsb, MutableByteSpan(data));
  if (st != Status::Ok) return st;

  const int32_t adcP = static_cast<int32_t>(raw20(&data[0]));
  const int32_t adcT = static_cast<int32_t>(raw20(&data[3]));

  // Temperature first: it produces t_fine, which the pressure routine needs
  // (section 4.2.3 p.25).
  int32_t tFine = 0;
  out.temperatureCentiC = compensateTemperature(adcT, cal_, tFine);
  out.pressurePaQ24_8 = compensatePressure(adcP, tFine, cal_);
  return Status::Ok;
}

}  // namespace cn
