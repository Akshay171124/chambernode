#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include "hal/serial_port.hpp"

// Scripted serial port. feed() queues RX bytes; every write() lands in `tx`.
// `maxWrite` caps the bytes one write() accepts, to model a full TX ring.
class FakeSerialPort : public cn::SerialPort {
 public:
  std::vector<uint8_t> tx;
  size_t maxWrite = SIZE_MAX;
  size_t writeCalls = 0;

  void feed(const std::vector<uint8_t>& bytes) { rx_.insert(rx_.end(), bytes.begin(), bytes.end()); }

  size_t write(cn::ByteSpan data) override {
    ++writeCalls;
    const size_t n = std::min(data.size, maxWrite);
    tx.insert(tx.end(), data.data, data.data + n);
    return n;
  }
  size_t read(cn::MutableByteSpan out) override {
    const size_t n = std::min(out.size, rx_.size() - pos_);
    std::copy_n(rx_.begin() + static_cast<std::ptrdiff_t>(pos_), n, out.data);
    pos_ += n;
    return n;
  }

 private:
  std::vector<uint8_t> rx_;
  size_t pos_ = 0;
};
