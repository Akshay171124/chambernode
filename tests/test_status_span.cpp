#include <gtest/gtest.h>

#include <cstdint>

#include "hal/span.hpp"
#include "hal/status.hpp"

TEST(Status, NamesEveryValue) {
  EXPECT_STREQ(cn::toString(cn::Status::Ok), "Ok");
  EXPECT_STREQ(cn::toString(cn::Status::Nack), "Nack");
  EXPECT_STREQ(cn::toString(cn::Status::NotInitialized), "NotInitialized");
}

TEST(ByteSpan, SubspanAndIndexing) {
  const uint8_t raw[] = {1, 2, 3, 4};
  cn::ByteSpan s(raw);
  EXPECT_EQ(s.size, 4u);
  EXPECT_EQ(s.subspan(1, 2)[1], 3);
  EXPECT_EQ(s.subspan(3, 5).size, 1u);  // count is clamped to the end
}
