#include <gtest/gtest.h>

#include <array>
#include <numeric>
#include <string>
#include <vector>

#include "protocol/cobs.hpp"
#include "vector_loader.hpp"

namespace {

std::vector<uint8_t> encode(const std::vector<uint8_t>& in) {
  std::vector<uint8_t> out(cn::cobsMaxEncodedSize(in.size()));
  const size_t n = cn::cobsEncode(cn::ByteSpan(in.data(), in.size()),
                                  cn::MutableByteSpan(out.data(), out.size()));
  out.resize(n);
  return out;
}

}  // namespace

TEST(Cobs, CanonicalExamplesFromVectors) {
  const auto doc = cn::loadVectors("cobs.json");
  const auto& cases = doc.at("cases");
  ASSERT_GE(cases.size(), 50u);
  for (const auto& c : cases) {
    const std::string name = c.at("name").get<std::string>();
    const auto decoded = cn::hexToBytes(c.at("decoded_hex").get<std::string>());
    const auto encoded = cn::hexToBytes(c.at("encoded_hex").get<std::string>());
    EXPECT_EQ(encode(decoded), encoded) << name;

    std::vector<uint8_t> out(decoded.size() + 1);
    size_t len = 99;
    ASSERT_EQ(cn::cobsDecode(cn::ByteSpan(encoded.data(), encoded.size()),
                             cn::MutableByteSpan(out.data(), out.size()), len),
              cn::CobsError::Ok)
        << name;
    out.resize(len);
    EXPECT_EQ(out, decoded) << name;
  }
}

TEST(Cobs, Final254RunHasNoTrailingBlock) {
  std::vector<uint8_t> in(254);
  std::iota(in.begin(), in.end(), 1);  // 01..FE
  std::array<uint8_t, 300> out{};
  ASSERT_EQ(cn::cobsEncode(cn::ByteSpan(in.data(), in.size()),
                           cn::MutableByteSpan(out.data(), out.size())),
            255u);
  EXPECT_EQ(out[0], 0xFF);
}

TEST(Cobs, Run254FollowedByMoreInputStartsNewBlock) {
  std::vector<uint8_t> in(254);
  std::iota(in.begin(), in.end(), 1);
  in.push_back(0x00);
  const auto enc = encode(in);
  // FF + 254 data + 01 (empty block closed by the zero) + 01 (final empty block)
  ASSERT_EQ(enc.size(), 257u);
  EXPECT_EQ(enc[0], 0xFF);
  EXPECT_EQ(enc[255], 0x01);
  EXPECT_EQ(enc[256], 0x01);
}

TEST(Cobs, DecodeAcceptsNonCanonicalTrailingBlock) {
  std::vector<uint8_t> enc(256);
  enc[0] = 0xFF;
  for (size_t i = 0; i < 254; ++i) enc[1 + i] = static_cast<uint8_t>(i + 1);
  enc[255] = 0x01;
  std::array<uint8_t, 300> out{};
  size_t len = 0;
  ASSERT_EQ(cn::cobsDecode(cn::ByteSpan(enc.data(), enc.size()),
                           cn::MutableByteSpan(out.data(), out.size()), len),
            cn::CobsError::Ok);
  ASSERT_EQ(len, 254u);
  for (size_t i = 0; i < 254; ++i) EXPECT_EQ(out[i], i + 1);
}

TEST(Cobs, DecodeRejectsZero) {
  const std::array<uint8_t, 2> in{0x02, 0x00};
  std::array<uint8_t, 8> out{};
  size_t len = 0;
  EXPECT_EQ(cn::cobsDecode(cn::ByteSpan(in), cn::MutableByteSpan(out), len),
            cn::CobsError::ZeroInInput);
  const std::array<uint8_t, 2> lead{0x00, 0x01};
  EXPECT_EQ(cn::cobsDecode(cn::ByteSpan(lead), cn::MutableByteSpan(out), len),
            cn::CobsError::ZeroInInput);
}

TEST(Cobs, DecodeRejectsOverrun) {
  const std::array<uint8_t, 3> in{0x05, 0x11, 0x22};
  std::array<uint8_t, 8> out{};
  size_t len = 0;
  EXPECT_EQ(cn::cobsDecode(cn::ByteSpan(in), cn::MutableByteSpan(out), len),
            cn::CobsError::Truncated);
  EXPECT_EQ(cn::cobsDecode(cn::ByteSpan(nullptr, 0), cn::MutableByteSpan(out), len),
            cn::CobsError::Truncated);
}

TEST(Cobs, DecodeReportsOutputTooSmall) {
  const std::array<uint8_t, 4> in{0x03, 0x11, 0x22, 0x01};  // decodes to {11,22}
  std::array<uint8_t, 1> out{};
  size_t len = 0;
  EXPECT_EQ(cn::cobsDecode(cn::ByteSpan(in), cn::MutableByteSpan(out), len),
            cn::CobsError::OutputTooSmall);
}

TEST(Cobs, EncodedNeverContainsZero) {
  for (size_t n = 0; n <= 600; ++n) {
    std::vector<uint8_t> in(n);
    for (size_t i = 0; i < n; ++i) in[i] = (i % 7 == 6) ? 0 : static_cast<uint8_t>(i % 255 + 1);
    const auto enc = encode(in);
    ASSERT_FALSE(enc.empty()) << n;
    ASSERT_LE(enc.size(), cn::cobsMaxEncodedSize(n)) << n;
    for (uint8_t b : enc) ASSERT_NE(b, 0) << n;
    std::vector<uint8_t> dec(n + 1);
    size_t len = 0;
    ASSERT_EQ(cn::cobsDecode(cn::ByteSpan(enc.data(), enc.size()),
                             cn::MutableByteSpan(dec.data(), dec.size()), len),
              cn::CobsError::Ok)
        << n;
    dec.resize(len);
    ASSERT_EQ(dec, in) << n;
  }
}

TEST(Cobs, RoundTripLongNonZeroRuns) {
  for (size_t n : {253u, 254u, 255u, 507u, 508u, 509u, 762u}) {
    std::vector<uint8_t> in(n, 0xAB);
    const auto enc = encode(in);
    EXPECT_EQ(enc.size(), n + (n + 253) / 254) << n;  // canonical: ceil(n/254) code bytes
    std::vector<uint8_t> dec(n + 1);
    size_t len = 0;
    ASSERT_EQ(cn::cobsDecode(cn::ByteSpan(enc.data(), enc.size()),
                             cn::MutableByteSpan(dec.data(), dec.size()), len),
              cn::CobsError::Ok);
    dec.resize(len);
    EXPECT_EQ(dec, in) << n;
  }
}

TEST(Cobs, EncodeReportsTooSmall) {
  std::array<uint8_t, 10> in{};
  in.fill(0x55);
  std::array<uint8_t, 10> out{};
  EXPECT_EQ(cn::cobsEncode(cn::ByteSpan(in), cn::MutableByteSpan(out)), 0u);
  std::array<uint8_t, 11> out11{};
  EXPECT_EQ(cn::cobsEncode(cn::ByteSpan(in), cn::MutableByteSpan(out11)), 11u);
  EXPECT_EQ(cn::cobsEncode(cn::ByteSpan(in), cn::MutableByteSpan(nullptr, 0)), 0u);
}

TEST(Cobs, MaxEncodedSizeFormula) {
  EXPECT_EQ(cn::cobsMaxEncodedSize(0), 1u);
  EXPECT_EQ(cn::cobsMaxEncodedSize(253), 254u);
  EXPECT_EQ(cn::cobsMaxEncodedSize(254), 256u);
  EXPECT_EQ(cn::cobsMaxEncodedSize(262), 264u);
}
