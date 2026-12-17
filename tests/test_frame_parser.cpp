#include <gtest/gtest.h>

#include <random>
#include <vector>

#include "protocol/cobs.hpp"
#include "protocol/frame_parser.hpp"
#include "vector_loader.hpp"

namespace {

using Bytes = std::vector<uint8_t>;

struct Msg {
  uint8_t seq;
  uint8_t cmd;
  Bytes payload;
};

Bytes wire(const Msg& m) {
  cn::Frame f;
  f.seq = m.seq;
  f.cmd = m.cmd;
  f.len = static_cast<uint16_t>(m.payload.size());
  for (size_t i = 0; i < m.payload.size(); ++i) f.payload[i] = m.payload[i];
  Bytes out(cn::kMaxEncodedFrame);
  out.resize(cn::encodeFrame(f, cn::MutableByteSpan(out.data(), out.size())));
  return out;
}

bool same(const Msg& a, const Msg& b) {
  return a.seq == b.seq && a.cmd == b.cmd && a.payload == b.payload;
}

// Feeds bytes; collects every completed frame as a Msg.
std::vector<Msg> feed(cn::FrameParser& p, const Bytes& bytes) {
  std::vector<Msg> got;
  for (uint8_t b : bytes) {
    if (p.push(b)) {
      got.push_back({p.frame().seq, p.frame().cmd, Bytes(p.frame().payload.begin(),
                                                         p.frame().payload.begin() + p.frame().len)});
    }
  }
  return got;
}

void append(Bytes& dst, const Bytes& src) { dst.insert(dst.end(), src.begin(), src.end()); }

const Msg kA{0x10, 0x01, {'h', 'e', 'l', 'l', 'o'}};
const Msg kB{0x11, 0x02, {1, 2, 3, 4, 5, 6}};
const Msg kC{0x12, 0x03, {0, 0x11, 0, 0, 0x22}};

uint32_t totalErrors(const cn::ParserCounters& c) {
  return c.cobsErrors + c.crcErrors + c.lengthErrors + c.overflows;
}

}  // namespace

TEST(FrameParser, BackToBackFrames) {
  cn::FrameParser p;
  Bytes in = wire(kA);
  append(in, wire(kB));
  const auto got = feed(p, in);
  ASSERT_EQ(got.size(), 2u);
  EXPECT_EQ(got[0].payload, kA.payload);
  EXPECT_EQ(got[1].payload, kB.payload);
  EXPECT_EQ(p.counters().framesOk, 2u);
  EXPECT_EQ(totalErrors(p.counters()), 0u);
}

// The dispatcher's dedup key is this CRC, so pin it to the bytes on the wire:
// the shared vector's frame, COBS-decoded, ends in the CRC little-endian.
TEST(FrameParser, FrameCrcIsTheLittleEndianTrailerOfTheWireFrame) {
  const auto doc = cn::loadVectors("frames.json");
  for (const auto& c : doc.at("cases")) {
    if (c.at("name") != "ping_hello_seq16") continue;
    const Bytes w = cn::hexToBytes(c.at("wire_hex").get<std::string>());
    ASSERT_EQ(w.back(), 0x00);
    Bytes decoded(cn::kMaxDecodedFrame);
    size_t n = 0;
    ASSERT_EQ(cn::cobsDecode(cn::ByteSpan(w.data(), w.size() - 1),
                             cn::MutableByteSpan(decoded.data(), decoded.size()), n),
              cn::CobsError::Ok);
    ASSERT_GE(n, 6u);
    const uint16_t wireCrc = static_cast<uint16_t>(decoded[n - 2] | (decoded[n - 1] << 8));

    cn::FrameParser p;
    bool got = false;
    for (uint8_t b : w) got = p.push(b) || got;
    ASSERT_TRUE(got);
    EXPECT_EQ(p.frameCrc(), wireCrc);
    EXPECT_EQ(p.frameCrc(), 0xB69A);  // 9A B6 on the wire, little-endian
    return;
  }
  FAIL() << "ping_hello_seq16 vector missing";
}

TEST(FrameParser, LeadingDelimitersIgnored) {
  cn::FrameParser p;
  Bytes in = {0, 0};
  append(in, wire(kA));
  EXPECT_EQ(feed(p, in).size(), 1u);
  EXPECT_EQ(p.counters().framesOk, 1u);
  EXPECT_EQ(totalErrors(p.counters()), 0u);
}

TEST(FrameParser, BitFlipIsDroppedThenRecovers) {
  cn::FrameParser p;
  Bytes a = wire(kA);
  ASSERT_NE(a[6], 0x00);
  a[6] ^= 0x08;  // payload byte, result is non-zero: pure CRC failure
  ASSERT_NE(a[6], 0x00);
  Bytes in = a;
  append(in, wire(kB));
  const auto got = feed(p, in);
  ASSERT_EQ(got.size(), 1u);
  EXPECT_TRUE(got[0].payload == kB.payload && got[0].seq == kB.seq);
  EXPECT_EQ(p.counters().framesOk, 1u);
  EXPECT_EQ(p.counters().crcErrors, 1u);
  EXPECT_EQ(p.counters().cobsErrors, 0u);
  EXPECT_EQ(p.counters().lengthErrors, 0u);
  EXPECT_EQ(p.counters().overflows, 0u);
}

TEST(FrameParser, BitFlipCreatingDelimiterSplitsFrameThenRecovers) {
  cn::FrameParser p;
  Bytes a = wire(kA);
  ASSERT_EQ(a[4], 0x08);  // COBS code byte; bit 3 cleared gives 0x00
  a[4] ^= 0x08;
  Bytes in = a;
  append(in, wire(kB));
  const auto got = feed(p, in);
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0].seq, kB.seq);
  // Fragment 1 (04 10 01 05) decodes to 3 bytes -> TooShort; fragment 2 has a
  // code byte pointing past its end -> COBS Truncated.
  EXPECT_EQ(p.counters().framesOk, 1u);
  EXPECT_EQ(p.counters().lengthErrors, 1u);
  EXPECT_EQ(p.counters().cobsErrors, 1u);
  EXPECT_EQ(p.counters().crcErrors, 0u);
  EXPECT_EQ(p.counters().overflows, 0u);
}

TEST(FrameParser, TruncatedFrameRecovers) {
  cn::FrameParser p;
  Bytes a = wire(kA);
  a.pop_back();                 // delimiter
  a.resize(a.size() - 3);       // last 3 body bytes
  Bytes in = a;
  in.push_back(0);
  append(in, wire(kB));
  const auto got = feed(p, in);
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0].seq, kB.seq);
  EXPECT_EQ(totalErrors(p.counters()), 1u);
}

TEST(FrameParser, MissingDelimiterMergesTwoFramesThenRecovers) {
  cn::FrameParser p;
  Bytes in = wire(kA);
  in.pop_back();  // A loses its delimiter and merges with B
  append(in, wire(kB));
  append(in, wire(kC));
  const auto got = feed(p, in);
  ASSERT_FALSE(got.empty());
  EXPECT_EQ(got.back().seq, kC.seq);
  EXPECT_EQ(got.back().payload, kC.payload);
  EXPECT_EQ(got.size(), 1u);
  EXPECT_GE(totalErrors(p.counters()), 1u);
}

TEST(FrameParser, GarbageWithoutDelimiterOverflows) {
  cn::FrameParser p;
  Bytes in(1000, 0x55);
  in.push_back(0);
  append(in, wire(kB));
  const auto got = feed(p, in);
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0].seq, kB.seq);
  EXPECT_EQ(p.counters().overflows, 1u);
  EXPECT_EQ(p.state(), cn::ParserState::Accumulating);
}

TEST(FrameParser, DiscardingStateIsVisibleUntilDelimiter) {
  cn::FrameParser p;
  for (size_t i = 0; i < cn::kMaxEncodedFrame + 5; ++i) p.push(0x55);
  EXPECT_EQ(p.state(), cn::ParserState::Discarding);
  p.push(0);
  EXPECT_EQ(p.state(), cn::ParserState::Accumulating);
  EXPECT_EQ(p.counters().overflows, 1u);
}

TEST(FrameParser, MaxSizeFramesParse) {
  cn::FrameParser p;
  Msg ramp{9, 1, {}};
  for (int i = 0; i < 256; ++i) ramp.payload.push_back(static_cast<uint8_t>(i & 0xFF));
  Msg nz{10, 1, {}};
  for (int i = 1; i <= 254; ++i) nz.payload.push_back(static_cast<uint8_t>(i));
  Bytes in = wire(ramp);
  append(in, wire(nz));
  const auto got = feed(p, in);
  ASSERT_EQ(got.size(), 2u);
  EXPECT_EQ(got[0].payload, ramp.payload);
  EXPECT_EQ(got[1].payload, nz.payload);
  EXPECT_EQ(totalErrors(p.counters()), 0u);
}

TEST(FrameParser, RandomSingleCorruptionNeverLosesOtherFrames) {
  for (unsigned seed = 0; seed < 200; ++seed) {
    std::mt19937 rng(seed);
    std::vector<Msg> msgs;
    std::vector<Bytes> wires;
    for (int i = 0; i < 50; ++i) {
      Msg m;
      m.seq = static_cast<uint8_t>(rng());
      m.cmd = static_cast<uint8_t>(rng());
      m.payload.resize(rng() % 41);
      for (auto& b : m.payload) b = static_cast<uint8_t>(rng());
      wires.push_back(wire(m));
      msgs.push_back(m);
    }
    const size_t victim = rng() % msgs.size();
    const size_t byteIdx = rng() % (wires[victim].size() - 1);  // never the delimiter
    wires[victim][byteIdx] ^= static_cast<uint8_t>(1u << (rng() % 8));

    Bytes stream;
    for (const auto& w : wires) append(stream, w);
    cn::FrameParser p;
    const auto got = feed(p, stream);

    EXPECT_GE(p.counters().framesOk, 49u) << "seed " << seed;
    // Every untouched frame must appear, in order (a corrupted one that still
    // passes the CRC is impossible for a single-bit flip).
    size_t next = 0;
    for (size_t i = 0; i < msgs.size(); ++i) {
      if (i == victim) continue;
      while (next < got.size() && !same(got[next], msgs[i])) ++next;
      ASSERT_LT(next, got.size()) << "seed " << seed << " lost frame " << i;
      ++next;
    }
  }
}
