#pragma once

#include <array>
#include <cstdint>

#include "protocol/frame.hpp"

namespace cn {

struct ParserCounters {
  uint32_t framesOk = 0;
  uint32_t cobsErrors = 0;
  uint32_t crcErrors = 0;
  uint32_t lengthErrors = 0;
  uint32_t overflows = 0;
};

// Accumulating: collecting COBS bytes until a 0x00 delimiter.
// Discarding:   the frame overflowed; ignore bytes until the next 0x00.
enum class ParserState : uint8_t { Accumulating, Discarding };

// Byte-at-a-time RX parser. Allocates nothing; all buffers are fixed-size
// members. Corrupt frames are dropped and counted, never reported upward.
class FrameParser {
 public:
  // Returns true when a valid frame has just completed (read it via frame()).
  bool push(uint8_t b);

  const Frame& frame() const { return frame_; }
  uint16_t frameCrc() const { return frameCrc_; }
  const ParserCounters& counters() const { return counters_; }
  ParserState state() const { return state_; }

 private:
  bool finishFrame();

  ParserState state_ = ParserState::Accumulating;
  ParserCounters counters_{};
  std::array<uint8_t, kMaxEncodedFrame - 1> enc_{};
  size_t encLen_ = 0;
  std::array<uint8_t, kMaxDecodedFrame> dec_{};
  Frame frame_{};
  uint16_t frameCrc_ = 0;
};

}  // namespace cn
