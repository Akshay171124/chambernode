#include "protocol/frame.hpp"

#include "protocol/crc16.hpp"

namespace cn {

size_t encodeFrame(const Frame& f, MutableByteSpan out) {
  if (f.len > kMaxPayload) return 0;
  uint8_t raw[kMaxDecodedFrame];
  size_t n = 0;
  raw[n++] = f.seq;
  raw[n++] = f.cmd;
  raw[n++] = static_cast<uint8_t>(f.len & 0xFF);
  raw[n++] = static_cast<uint8_t>(f.len >> 8);
  for (size_t i = 0; i < f.len; ++i) raw[n++] = f.payload[i];
  const uint16_t crc = crc16CcittFalse(ByteSpan(raw, n));
  raw[n++] = static_cast<uint8_t>(crc & 0xFF);
  raw[n++] = static_cast<uint8_t>(crc >> 8);

  const size_t enc = cobsEncode(ByteSpan(raw, n), out);
  if (enc == 0 || enc >= out.size) return 0;  // need room for the delimiter
  out[enc] = 0x00;
  return enc + 1;
}

FrameError decodeFrame(ByteSpan d, Frame& out, uint16_t& crcOut) {
  if (d.size < kFrameHeaderSize + kFrameCrcSize) return FrameError::TooShort;
  const uint16_t len = static_cast<uint16_t>(d[2] | (d[3] << 8));
  if (len > kMaxPayload || len != d.size - (kFrameHeaderSize + kFrameCrcSize)) {
    return FrameError::LengthMismatch;
  }
  const size_t body = kFrameHeaderSize + len;
  const uint16_t rx = static_cast<uint16_t>(d[body] | (d[body + 1] << 8));
  if (crc16CcittFalse(d.subspan(0, body)) != rx) return FrameError::CrcMismatch;

  out.seq = d[0];
  out.cmd = d[1];
  out.len = len;
  for (size_t i = 0; i < len; ++i) out.payload[i] = d[kFrameHeaderSize + i];
  crcOut = rx;
  return FrameError::Ok;
}

}  // namespace cn
