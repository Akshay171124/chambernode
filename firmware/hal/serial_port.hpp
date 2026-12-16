#pragma once

#include <cstddef>

#include "hal/span.hpp"

namespace cn {

// Byte stream to the host. Both calls are non-blocking and return the number
// of bytes actually accepted / produced.
class SerialPort {
 public:
  virtual ~SerialPort() = default;
  virtual size_t write(ByteSpan data) = 0;
  virtual size_t read(MutableByteSpan out) = 0;
};

}  // namespace cn
