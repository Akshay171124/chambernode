#include "protocol/log_frame.hpp"

#include "protocol/commands.hpp"
#include "protocol/frame.hpp"

namespace cn {

size_t encodeLogFrame(uint8_t seq, LogLevel level, const char* text, MutableByteSpan out) {
  Frame f;
  f.seq = seq;
  f.cmd = static_cast<uint8_t>(Cmd::Log);
  f.payload[0] = static_cast<uint8_t>(level);
  size_t n = 0;
  if (text != nullptr) {
    while (n < kMaxLogText && text[n] != '\0') {
      f.payload[1 + n] = static_cast<uint8_t>(text[n]);
      ++n;
    }
  }
  f.len = static_cast<uint16_t>(1 + n);
  return encodeFrame(f, out);
}

}  // namespace cn
