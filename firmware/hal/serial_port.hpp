#pragma once

#include <cstddef>

#include "hal/span.hpp"

namespace cn {

// Byte stream to the host.
// write() may block until every byte is queued for transmission, and returns
// the number of bytes accepted. Callers rely on full writes: main.cpp sends a
// whole frame per call and does not retry a remainder, so implementations
// must accept all of `data`.
// read() never blocks; it returns the number of bytes copied (0 if none).
class SerialPort {
 public:
  virtual ~SerialPort() = default;
  virtual size_t write(ByteSpan data) = 0;
  virtual size_t read(MutableByteSpan out) = 0;
};

}  // namespace cn
