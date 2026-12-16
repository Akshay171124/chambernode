#include "protocol/frame_parser.hpp"

namespace cn {

bool FrameParser::push(uint8_t b) {
  switch (state_) {
    case ParserState::Accumulating:
      if (b == 0x00) {
        if (encLen_ == 0) return false;  // leading/repeated delimiter: ignore
        const bool ok = finishFrame();
        encLen_ = 0;
        return ok;
      }
      if (encLen_ >= enc_.size()) {
        ++counters_.overflows;
        encLen_ = 0;
        state_ = ParserState::Discarding;
        return false;
      }
      enc_[encLen_++] = b;
      return false;

    case ParserState::Discarding:
      if (b == 0x00) {
        encLen_ = 0;
        state_ = ParserState::Accumulating;
      }
      return false;
  }
  return false;
}

bool FrameParser::finishFrame() {
  size_t decLen = 0;
  if (cobsDecode(ByteSpan(enc_.data(), encLen_), MutableByteSpan(dec_), decLen) != CobsError::Ok) {
    ++counters_.cobsErrors;
    return false;
  }
  uint16_t crc = 0;
  switch (decodeFrame(ByteSpan(dec_.data(), decLen), frame_, crc)) {
    case FrameError::Ok:
      frameCrc_ = crc;
      ++counters_.framesOk;
      return true;
    case FrameError::TooShort:
    case FrameError::LengthMismatch:
      ++counters_.lengthErrors;
      return false;
    case FrameError::CrcMismatch:
      ++counters_.crcErrors;
      return false;
  }
  return false;
}

}  // namespace cn
