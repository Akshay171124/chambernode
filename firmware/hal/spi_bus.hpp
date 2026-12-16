#pragma once

#include <cstdint>

#include "hal/span.hpp"
#include "hal/status.hpp"

namespace cn {

// Abstract SPI master (mode 0, MSB first). Chip select is explicit so a
// driver can hold CS low across several transfers (command, then data).
class SpiBus {
 public:
  virtual ~SpiBus() = default;
  virtual void select() = 0;
  virtual void deselect() = 0;
  // tx.size must equal rx.size.
  [[nodiscard]] virtual Status transfer(ByteSpan tx, MutableByteSpan rx) = 0;
  [[nodiscard]] virtual Status write(ByteSpan tx) = 0;
  // Clocks out `fill` for every byte read.
  [[nodiscard]] virtual Status read(MutableByteSpan rx, uint8_t fill = 0x00) = 0;
};

}  // namespace cn
