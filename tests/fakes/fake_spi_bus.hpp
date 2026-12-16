#pragma once

#include <cstdint>
#include <vector>

#include "hal/spi_bus.hpp"

class FakeSpiDevice {
 public:
  virtual ~FakeSpiDevice() = default;
  virtual void select() = 0;
  virtual uint8_t exchange(uint8_t mosi) = 0;
  virtual void deselect() = 0;
};

// With no device attached MISO floats high, so every byte reads 0xFF.
class FakeSpiBus : public cn::SpiBus {
 public:
  void attach(FakeSpiDevice& d) { device_ = &d; }

  void select() override {
    selected_ = true;
    windows_.emplace_back();
    if (device_) device_->select();
  }
  void deselect() override {
    selected_ = false;
    if (device_) device_->deselect();
  }

  cn::Status transfer(cn::ByteSpan tx, cn::MutableByteSpan rx) override {
    if (tx.size != rx.size) return cn::Status::InvalidArg;
    for (size_t i = 0; i < tx.size; ++i) rx[i] = exchange(tx[i]);
    return cn::Status::Ok;
  }
  cn::Status write(cn::ByteSpan tx) override {
    for (size_t i = 0; i < tx.size; ++i) (void)exchange(tx[i]);
    return cn::Status::Ok;
  }
  cn::Status read(cn::MutableByteSpan rx, uint8_t fill = 0x00) override {
    for (size_t i = 0; i < rx.size; ++i) rx[i] = exchange(fill);
    return cn::Status::Ok;
  }

  // MOSI bytes of each chip-select window, in order.
  const std::vector<std::vector<uint8_t>>& windows() const { return windows_; }

 private:
  uint8_t exchange(uint8_t mosi) {
    if (selected_) windows_.back().push_back(mosi);
    return device_ ? device_->exchange(mosi) : 0xFF;
  }

  FakeSpiDevice* device_ = nullptr;
  bool selected_ = false;
  std::vector<std::vector<uint8_t>> windows_;
};
