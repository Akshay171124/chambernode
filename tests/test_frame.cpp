#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "protocol/crc16.hpp"
#include "protocol/frame.hpp"
#include "vector_loader.hpp"

namespace {

cn::Frame makeFrame(uint8_t seq, uint8_t cmd, const std::vector<uint8_t>& payload) {
  cn::Frame f;
  f.seq = seq;
  f.cmd = cmd;
  f.len = static_cast<uint16_t>(payload.size());
  for (size_t i = 0; i < payload.size(); ++i) f.payload[i] = payload[i];
  return f;
}

std::vector<uint8_t> encode(const cn::Frame& f) {
  std::vector<uint8_t> out(cn::kMaxEncodedFrame);
  const size_t n = cn::encodeFrame(f, cn::MutableByteSpan(out.data(), out.size()));
  out.resize(n);
  return out;
}

// Builds a decoded (pre-COBS) frame by hand so tests can corrupt it.
std::vector<uint8_t> rawFrame(uint8_t seq, uint8_t cmd, const std::vector<uint8_t>& payload) {
  const cn::Frame f = makeFrame(seq, cmd, payload);
  std::vector<uint8_t> raw = {seq, cmd, static_cast<uint8_t>(f.len & 0xFF),
                              static_cast<uint8_t>(f.len >> 8)};
  raw.insert(raw.end(), payload.begin(), payload.end());
  const uint16_t crc = cn::crc16CcittFalse(cn::ByteSpan(raw.data(), raw.size()));
  raw.push_back(static_cast<uint8_t>(crc & 0xFF));
  raw.push_back(static_cast<uint8_t>(crc >> 8));
  return raw;
}

}  // namespace

TEST(Frame, ConstantsMatchSpec) {
  EXPECT_EQ(cn::kMaxPayload, 256u);
  EXPECT_EQ(cn::kMaxDecodedFrame, 262u);
  EXPECT_EQ(cn::kMaxEncodedFrame, cn::cobsMaxEncodedSize(262) + 1);
}

TEST(Frame, EncodeMatchesSharedVectors) {
  const auto doc = cn::loadVectors("frames.json");
  const auto& cases = doc.at("cases");
  ASSERT_EQ(cases.size(), 6u);
  for (const auto& c : cases) {
    const std::string name = c.at("name").get<std::string>();
    const auto payload = cn::hexToBytes(c.at("payload_hex").get<std::string>());
    const auto wire = cn::hexToBytes(c.at("wire_hex").get<std::string>());
    const cn::Frame f = makeFrame(c.at("seq").get<uint8_t>(), c.at("cmd").get<uint8_t>(), payload);
    EXPECT_EQ(encode(f), wire) << name;
  }
}

TEST(Frame, DecodeRoundTrip) {
  const auto doc = cn::loadVectors("frames.json");
  for (const auto& c : doc.at("cases")) {
    const std::string name = c.at("name").get<std::string>();
    const auto payload = cn::hexToBytes(c.at("payload_hex").get<std::string>());
    const auto wire = cn::hexToBytes(c.at("wire_hex").get<std::string>());
    ASSERT_FALSE(wire.empty());
    ASSERT_EQ(wire.back(), 0x00) << name;
    std::vector<uint8_t> dec(cn::kMaxDecodedFrame);
    size_t n = 0;
    ASSERT_EQ(cn::cobsDecode(cn::ByteSpan(wire.data(), wire.size() - 1),
                             cn::MutableByteSpan(dec.data(), dec.size()), n),
              cn::CobsError::Ok)
        << name;
    cn::Frame out;
    uint16_t crc = 0;
    ASSERT_EQ(cn::decodeFrame(cn::ByteSpan(dec.data(), n), out, crc), cn::FrameError::Ok) << name;
    EXPECT_EQ(out.seq, c.at("seq").get<uint8_t>()) << name;
    EXPECT_EQ(out.cmd, c.at("cmd").get<uint8_t>()) << name;
    ASSERT_EQ(out.len, payload.size()) << name;
    EXPECT_EQ(std::vector<uint8_t>(out.payloadSpan().begin(), out.payloadSpan().end()), payload) << name;
    EXPECT_EQ(crc, static_cast<uint16_t>(dec[n - 2] | (dec[n - 1] << 8))) << name;
  }
}

TEST(Frame, RejectsOversizedPayload) {
  cn::Frame f;
  f.len = static_cast<uint16_t>(cn::kMaxPayload + 1);
  std::vector<uint8_t> out(1024);
  EXPECT_EQ(cn::encodeFrame(f, cn::MutableByteSpan(out.data(), out.size())), 0u);
}

TEST(Frame, RejectsTooSmallOutput) {
  const cn::Frame f = makeFrame(1, 1, {1, 2, 3});
  const size_t need = encode(f).size();
  std::vector<uint8_t> out(need);
  EXPECT_NE(cn::encodeFrame(f, cn::MutableByteSpan(out.data(), out.size())), 0u);
  EXPECT_EQ(cn::encodeFrame(f, cn::MutableByteSpan(out.data(), need - 1)), 0u);  // no room for delimiter
  EXPECT_EQ(cn::encodeFrame(f, cn::MutableByteSpan(out.data(), 2)), 0u);
}

TEST(Frame, DecodeDetectsCrcMismatch) {
  auto raw = rawFrame(5, 1, {9, 8, 7});
  cn::Frame out;
  uint16_t crc = 0;
  for (size_t i = 0; i < raw.size(); ++i) {  // flipping any single bit in len-consistent bytes
    if (i == 2 || i == 3) continue;          // those become LengthMismatch instead
    auto bad = raw;
    bad[i] ^= 0x10;
    EXPECT_EQ(cn::decodeFrame(cn::ByteSpan(bad.data(), bad.size()), out, crc), cn::FrameError::CrcMismatch)
        << "byte " << i;
  }
}

TEST(Frame, DecodeDetectsLengthMismatch) {
  cn::Frame out;
  uint16_t crc = 0;
  const auto raw = rawFrame(5, 1, {9, 8, 7});
  EXPECT_EQ(cn::decodeFrame(cn::ByteSpan(raw.data(), 5), out, crc), cn::FrameError::TooShort);
  EXPECT_EQ(cn::decodeFrame(cn::ByteSpan(), out, crc), cn::FrameError::TooShort);

  auto longer = raw;
  longer.push_back(0);
  EXPECT_EQ(cn::decodeFrame(cn::ByteSpan(longer.data(), longer.size()), out, crc),
            cn::FrameError::LengthMismatch);
  EXPECT_EQ(cn::decodeFrame(cn::ByteSpan(raw.data(), raw.size() - 1), out, crc),
            cn::FrameError::LengthMismatch);

  auto lying = raw;  // len says 0x0200+ with a valid-looking size
  lying[3] = 0x01;
  lying[2] = 0x01;   // len = 257 > kMaxPayload
  EXPECT_EQ(cn::decodeFrame(cn::ByteSpan(lying.data(), lying.size()), out, crc),
            cn::FrameError::LengthMismatch);
}

namespace {

// Self-consistent decoded frame with `n` payload bytes and a valid CRC, built
// without going through Frame (whose payload is capped at kMaxPayload).
std::vector<uint8_t> consistentRaw(size_t n) {
  std::vector<uint8_t> raw = {1, 2, static_cast<uint8_t>(n & 0xFF), static_cast<uint8_t>(n >> 8)};
  for (size_t i = 0; i < n; ++i) raw.push_back(static_cast<uint8_t>(i + 1));
  const uint16_t crc = cn::crc16CcittFalse(cn::ByteSpan(raw.data(), raw.size()));
  raw.push_back(static_cast<uint8_t>(crc & 0xFF));
  raw.push_back(static_cast<uint8_t>(crc >> 8));
  return raw;
}

}  // namespace

TEST(Frame, DecodeAcceptsConsistent256ByteBoundary) {
  const auto raw = consistentRaw(256);
  ASSERT_EQ(raw.size(), cn::kMaxDecodedFrame);
  cn::Frame out;
  uint16_t crc = 0;
  ASSERT_EQ(cn::decodeFrame(cn::ByteSpan(raw.data(), raw.size()), out, crc), cn::FrameError::Ok);
  EXPECT_EQ(out.len, 256u);
  EXPECT_EQ(out.payload[255], 0);  // i + 1 wraps: 256 -> 0
  EXPECT_EQ(out.payload[0], 1);
}

TEST(Frame, DecodeRejectsSelfConsistentOversizedLength) {
  const auto raw = consistentRaw(257);  // len = 257 matches the size, and the CRC is valid
  ASSERT_EQ(raw.size(), cn::kMaxDecodedFrame + 1);
  cn::Frame out;
  uint16_t crc = 0;
  EXPECT_EQ(cn::decodeFrame(cn::ByteSpan(raw.data(), raw.size()), out, crc),
            cn::FrameError::LengthMismatch);
}
