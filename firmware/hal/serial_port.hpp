#pragma once

#include <cstddef>

#include "hal/span.hpp"

namespace cn {

// Byte stream to the host.
// write() returns the number of bytes accepted, which may be less than
// data.size (0 when the transmit buffer is full). It must not be assumed to
// take a whole frame: callers loop until every byte is accepted.
// read() never blocks; it returns the number of bytes copied (0 if none).
class SerialPort {
 public:
  virtual ~SerialPort() = default;
  virtual size_t write(ByteSpan data) = 0;
  virtual size_t read(MutableByteSpan out) = 0;
};

}  // namespace cn
