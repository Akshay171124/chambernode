#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "protocol/cobs.hpp"
#include "protocol/commands.hpp"
#include "protocol/frame.hpp"
#include "protocol/frame_parser.hpp"
#include "protocol/log_frame.hpp"

namespace {

cn::Frame parseOne(const std::vector<uint8_t>& wire) {
  cn::FrameParser p;
  bool got = false;
  for (uint8_t b : wire) got = p.push(b) || got;
  EXPECT_TRUE(got);
  return p.frame();
}

}  // namespace

TEST(LogFrame, EncodesLevelAndTruncates) {
  const std::string text(300, 'x');
  std::vector<uint8_t> out(cn::kMaxEncodedFrame);
  const size_t n = cn::encodeLogFrame(9, cn::LogLevel::Warn, text.c_str(),
                                      cn::MutableByteSpan(out.data(), out.size()));
  ASSERT_GT(n, 0u);
  out.resize(n);
  const cn::Frame f = parseOne(out);
  EXPECT_EQ(f.seq, 9);
  EXPECT_EQ(f.cmd, 0x4F);
  EXPECT_EQ(f.len, 256u);
  EXPECT_EQ(f.payload[0], static_cast<uint8_t>(cn::LogLevel::Warn));
  EXPECT_EQ(f.payload[1], 'x');
  EXPECT_EQ(f.payload[255], 'x');
}

TEST(LogFrame, ShortTextAndEmptyText) {
  std::vector<uint8_t> out(cn::kMaxEncodedFrame);
  size_t n = cn::encodeLogFrame(1, cn::LogLevel::Info, "boot",
                                cn::MutableByteSpan(out.data(), out.size()));
  std::vector<uint8_t> wire(out.begin(), out.begin() + n);
  cn::Frame f = parseOne(wire);
  ASSERT_EQ(f.len, 5u);
  EXPECT_EQ(f.payload[0], 0);
  EXPECT_EQ(std::string(f.payload.begin() + 1, f.payload.begin() + 5), "boot");

  n = cn::encodeLogFrame(2, cn::LogLevel::Error, "", cn::MutableByteSpan(out.data(), out.size()));
  wire.assign(out.begin(), out.begin() + n);
  f = parseOne(wire);
  EXPECT_EQ(f.len, 1u);
  EXPECT_EQ(f.payload[0], 2);
}

TEST(LogFrame, OutputTooSmallReturnsZero) {
  uint8_t tiny[4];
  EXPECT_EQ(cn::encodeLogFrame(0, cn::LogLevel::Info, "hello", cn::MutableByteSpan(tiny, 4)), 0u);
}
