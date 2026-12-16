#include "protocol/crc16.hpp"

namespace cn {

// Bitwise on purpose: no 512-byte table in flash/RAM, and at 115200 baud
// (~11.5 kB/s) a frame of <= 262 bytes costs well under a millisecond.
uint16_t crc16CcittFalse(ByteSpan data, uint16_t seed) {
  uint16_t crc = seed;
  for (const uint8_t byte : data) {
    crc = static_cast<uint16_t>(crc ^ (static_cast<uint16_t>(byte) << 8));
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc & 0x8000u) ? static_cast<uint16_t>((crc << 1) ^ 0x1021u)
                            : static_cast<uint16_t>(crc << 1);
    }
  }
  return crc;
}

}  // namespace cn
