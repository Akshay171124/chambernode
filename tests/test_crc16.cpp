#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "protocol/crc16.hpp"
#include "vector_loader.hpp"

TEST(Crc16, CatalogueCheckValue) {
  const uint8_t s[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  EXPECT_EQ(cn::crc16CcittFalse(cn::ByteSpan(s)), 0x29B1);
}

TEST(Crc16, EmptyIsInit) {
  EXPECT_EQ(cn::crc16CcittFalse(cn::ByteSpan(nullptr, 0)), 0xFFFF);
}

TEST(Crc16, IncrementalEqualsOneShot) {
  const uint8_t s[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  cn::ByteSpan all(s);
  EXPECT_EQ(cn::crc16CcittFalse(all.subspan(4, 5), cn::crc16CcittFalse(all.subspan(0, 4))), 0x29B1);
}

TEST(Crc16, SharedVectors) {
  const auto doc = cn::loadVectors("crc16.json");
  const auto& cases = doc.at("cases");
  ASSERT_GE(cases.size(), 6u);
  for (const auto& c : cases) {
    const std::string name = c.at("name").get<std::string>();
    const std::vector<uint8_t> input = cn::hexToBytes(c.at("input_hex").get<std::string>());
    const auto expected = static_cast<uint16_t>(std::stoul(c.at("crc16").get<std::string>(), nullptr, 16));
    EXPECT_EQ(cn::crc16CcittFalse(cn::ByteSpan(input.data(), input.size())), expected) << name;
  }
}
