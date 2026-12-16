#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "hal/span.hpp"
#include "protocol/cobs.hpp"

namespace cn {

// Wire layout (all multi-byte fields little-endian), before COBS:
//   seq u8 | cmd u8 | len u16 | payload[len] | crc16 u16
// The CRC covers seq..payload (header included). On the wire the COBS-encoded
// bytes are followed by one 0x00 delimiter.
constexpr size_t kMaxPayload = 256;
constexpr size_t kFrameHeaderSize = 4;
constexpr size_t kFrameCrcSize = 2;
constexpr size_t kMaxDecodedFrame = kFrameHeaderSize + kMaxPayload + kFrameCrcSize;  // 262
constexpr size_t kMaxEncodedFrame = cobsMaxEncodedSize(kMaxDecodedFrame) + 1;       // +1 delimiter

struct Frame {
  uint8_t seq = 0;
  uint8_t cmd = 0;
  uint16_t len = 0;
  std::array<uint8_t, kMaxPayload> payload{};

  ByteSpan payloadSpan() const { return ByteSpan(payload.data(), len); }
};

// Writes the COBS body plus the trailing 0x00. Returns bytes written, or 0 if
// `out` is too small or f.len > kMaxPayload.
size_t encodeFrame(const Frame& f, MutableByteSpan out);

enum class FrameError : uint8_t { Ok, TooShort, LengthMismatch, CrcMismatch };

// Parses a COBS-decoded frame. The length is checked before the CRC. On Ok,
// `crcOut` is the received (= computed) CRC.
FrameError decodeFrame(ByteSpan decoded, Frame& out, uint16_t& crcOut);

}  // namespace cn
