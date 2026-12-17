#include <gtest/gtest.h>

#include "util/spsc_ring.hpp"

TEST(SpscRing, FifoOrderAndCapacity) {
  cn::SpscRing<8> ring;
  for (uint8_t i = 1; i <= 8; ++i) EXPECT_TRUE(ring.push(i));
  EXPECT_EQ(ring.size(), 8u);
  EXPECT_FALSE(ring.push(9));
  EXPECT_EQ(ring.dropped(), 1u);
  for (uint8_t i = 1; i <= 8; ++i) {
    uint8_t v = 0;
    ASSERT_TRUE(ring.pop(v));
    EXPECT_EQ(v, i);
  }
  uint8_t v = 0;
  EXPECT_FALSE(ring.pop(v));
  EXPECT_EQ(ring.size(), 0u);
}

TEST(SpscRing, WrapsAroundManyTimes) {
  cn::SpscRing<4> ring;
  uint8_t expected = 0;
  uint8_t next = 0;
  for (int round = 0; round < 1000; ++round) {
    EXPECT_TRUE(ring.push(next++));
    EXPECT_TRUE(ring.push(next++));
    EXPECT_TRUE(ring.push(next++));
    for (int k = 0; k < 3; ++k) {
      uint8_t v = 0;
      ASSERT_TRUE(ring.pop(v));
      EXPECT_EQ(v, expected++);
    }
  }
  EXPECT_EQ(ring.dropped(), 0u);
}

TEST(SpscRing, WrapsPastTwoToThe32) {
  cn::SpscRing<8> ring;
  ring.seedIndicesForTest(0xFFFFFFF0u);
  uint8_t next = 0;
  uint8_t expected = 0;
  for (int i = 0; i < 64; ++i) {
    EXPECT_EQ(ring.size(), 0u);
    EXPECT_TRUE(ring.push(next++));
    EXPECT_EQ(ring.size(), 1u);
    uint8_t v = 0;
    ASSERT_TRUE(ring.pop(v));
    EXPECT_EQ(v, expected++);
    EXPECT_EQ(ring.size(), 0u);
  }
  // Fill and drain across the wrap point as well: indices are now past 2^32.
  ring.seedIndicesForTest(0xFFFFFFFCu);
  for (int round = 0; round < 8; ++round) {
    for (int k = 0; k < 8; ++k) EXPECT_TRUE(ring.push(next++));
    EXPECT_EQ(ring.size(), 8u);
    EXPECT_FALSE(ring.push(0xEE));  // full across the wrap
    for (int k = 0; k < 8; ++k) {
      uint8_t v = 0;
      ASSERT_TRUE(ring.pop(v));
      EXPECT_EQ(v, expected++);
    }
    EXPECT_EQ(ring.size(), 0u);
    uint8_t v = 0;
    EXPECT_FALSE(ring.pop(v));  // empty across the wrap
  }
}
