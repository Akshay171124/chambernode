#pragma once

#include <cstdio>
#include <string>
#include <vector>

#include "hal/i2c_bus.hpp"

class FakeI2cDevice {
 public:
  virtual ~FakeI2cDevice() = default;
  // Return true to ACK the address.
  virtual bool connect(uint8_t addr, bool read) = 0;
  // Return true to ACK the byte.
  virtual bool write(uint8_t byte) = 0;
  virtual uint8_t read() = 0;
  virtual void stop() = 0;
};

// Logs what a sigrok I2C decoder would annotate, so the same strings can be
// compared against real decoder output.
class FakeI2cBus : public cn::I2cBus {
 public:
  void attach(FakeI2cDevice& d) { devices_.push_back(&d); }

  cn::Status write(uint8_t addr, cn::ByteSpan data, bool stop = true) override {
    if (!start(addr, false)) return cn::Status::Nack;
    cn::Status st = cn::Status::Ok;
    for (size_t i = 0; i < data.size; ++i) {
      log_.push_back("Data write: " + hex(data[i]));
      if (active_->write(data[i])) {
        log_.push_back("ACK");
      } else {
        log_.push_back("NACK");
        st = cn::Status::Nack;
        stop = true;
        break;
      }
    }
    if (stop) endTransaction();
    return st;
  }

  cn::Status read(uint8_t addr, cn::MutableByteSpan data) override {
    if (!start(addr, true)) return cn::Status::Nack;
    for (size_t i = 0; i < data.size; ++i) {
      data[i] = active_->read();
      log_.push_back("Data read: " + hex(data[i]));
      log_.push_back(i + 1 == data.size ? "NACK" : "ACK");
    }
    endTransaction();
    return cn::Status::Ok;
  }

  cn::Status writeRead(uint8_t addr, cn::ByteSpan tx, cn::MutableByteSpan rx) override {
    cn::Status st = write(addr, tx, false);
    if (st != cn::Status::Ok) return st;
    return read(addr, rx);
  }

  cn::Status setFrequency(uint32_t hz) override {
    frequencyHz_ = hz;
    return cn::Status::Ok;
  }

  cn::Status recover(uint8_t& pulses) override {
    ++recoverCalls_;
    pulses = 0;
    return cn::Status::Ok;
  }

  const std::vector<std::string>& log() const { return log_; }
  uint32_t frequencyHz() const { return frequencyHz_; }
  int recoverCalls() const { return recoverCalls_; }

 private:
  static std::string hex(uint8_t v) {
    char buf[3];
    std::snprintf(buf, sizeof buf, "%02X", v);
    return buf;
  }

  // Emits Start / Start repeat and the address phase. On an address NACK the
  // bus is stopped. Returns true if a device ACKed.
  bool start(uint8_t addr, bool read) {
    log_.push_back(open_ ? "Start repeat" : "Start");
    if (open_ && active_) {
      // A repeated START ends the previous addressed transfer for the device.
      active_ = nullptr;
    }
    open_ = true;
    log_.push_back(std::string(read ? "Address read: " : "Address write: ") + hex(addr));
    for (auto* d : devices_) {
      if (d->connect(addr, read)) {
        active_ = d;
        log_.push_back("ACK");
        return true;
      }
    }
    log_.push_back("NACK");
    endTransaction();
    return false;
  }

  void endTransaction() {
    log_.push_back("Stop");
    if (active_) active_->stop();
    active_ = nullptr;
    open_ = false;
  }

  std::vector<FakeI2cDevice*> devices_;
  FakeI2cDevice* active_ = nullptr;
  bool open_ = false;
  std::vector<std::string> log_;
  uint32_t frequencyHz_ = 100000;
  int recoverCalls_ = 0;
};
