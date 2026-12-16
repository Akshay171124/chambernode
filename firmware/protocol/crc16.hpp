#pragma once

#include <cstdint>

#include "hal/span.hpp"

namespace cn {

// CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, no input/output reflection,
// xorout 0. Catalogue check value for "123456789" is 0x29B1.
// Pass the previous result as `seed` to continue over a split buffer.
uint16_t crc16CcittFalse(ByteSpan data, uint16_t seed = 0xFFFF);

}  // namespace cn
