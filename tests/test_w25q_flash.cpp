#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "drivers/w25q_flash.hpp"
#include "fakes/fake_clock.hpp"
#include "fakes/fake_spi_bus.hpp"
#include "fakes/w25q_fake_device.hpp"

namespace {

using Bytes = std::vector<uint8_t>;

struct Rig {
  FakeClock clock;
  FakeSpiBus bus;
  W25qFakeDevice dev;
  cn::W25qFlash flash;
  explicit Rig(uint8_t mfr = 0xEF, uint8_t type = 0x40, uint8_t cap = 0x16)
      : dev(clock, mfr, type, cap), flash(bus, clock) { bus.attach(dev); }

  cn::Status program(uint32_t addr, const Bytes& d) {
    return flash.program(addr, cn::ByteSpan(d.data(), d.size()));
  }
  Bytes read(uint32_t addr, size_t n) {
    Bytes out(n);
    EXPECT_EQ(flash.read(addr, cn::MutableByteSpan(out.data(), n)), cn::Status::Ok);
    return out;
  }
};

Bytes head(const Bytes& w, size_t n) { return Bytes(w.begin(), w.begin() + n); }

TEST(W25qFlash, JedecIdWindow) {
  Rig r;
  ASSERT_EQ(r.flash.init(), cn::Status::Ok);
  ASSERT_EQ(r.bus.windows().size(), 1u);
  EXPECT_EQ(r.bus.windows()[0], (Bytes{0x9F, 0, 0, 0}));
  EXPECT_EQ(r.flash.jedecId().manufacturer, 0xEF);
  EXPECT_EQ(r.flash.jedecId().memoryType, 0x40);
  EXPECT_EQ(r.flash.jedecId().capacity, 0x16);
}

TEST(W25qFlash, AbsentChipIsWrongDeviceNotHang) {
  FakeClock clock;
  FakeSpiBus bus;  // nothing attached: MISO floats high
  cn::W25qFlash flash(bus, clock);
  EXPECT_EQ(flash.init(), cn::Status::WrongDevice);
  EXPECT_EQ(bus.windows().size(), 1u);
  EXPECT_EQ(flash.jedecId().manufacturer, 0xFF);
  EXPECT_EQ(clock.nowUs(), 0u);
}

TEST(W25qFlash, NonWinbondIsWrongDevice) {
  Rig r(0xC2);
  EXPECT_EQ(r.flash.init(), cn::Status::WrongDevice);
  EXPECT_EQ(r.bus.windows().size(), 1u);
}

TEST(W25qFlash, WrongCapacityIsWrongDevice) {
  Rig r(0xEF, 0x40, 0x15);  // W25Q16: same maker and type, half the size
  EXPECT_EQ(r.flash.init(), cn::Status::WrongDevice);
  EXPECT_EQ(r.bus.windows().size(), 1u);
}

TEST(W25qFlash, W25q64IsAcceptedAsFourMiB) {
  Rig r(0xEF, 0x40, 0x17);  // W25Q64: larger part, used as a 4 MiB device
  EXPECT_EQ(r.flash.init(), cn::Status::Ok);
  EXPECT_EQ(r.flash.jedecId().capacity, 0x17);
}

TEST(W25qFlash, WrongTypeIsWrongDevice) {
  Rig r(0xEF, 0x70, 0x16);
  EXPECT_EQ(r.flash.init(), cn::Status::WrongDevice);
}

TEST(W25qFlash, UnalignedEraseRejected) {
  Rig r;
  EXPECT_EQ(r.flash.eraseSector(0x1234), cn::Status::InvalidArg);
  EXPECT_TRUE(r.bus.windows().empty());
}

TEST(W25qFlash, EraseSequenceAndPolling) {
  Rig r;
  r.dev.memory()[0x1000] = 0x00;
  r.dev.memory()[0x1FFF] = 0x12;
  ASSERT_EQ(r.flash.eraseSector(0x1000), cn::Status::Ok);
  const auto& w = r.bus.windows();
  ASSERT_GE(w.size(), 5u);
  EXPECT_EQ(w[0], (Bytes{0x06}));
  EXPECT_EQ(head(w[1], 1), (Bytes{0x05}));
  EXPECT_EQ(w[2], (Bytes{0x20, 0x00, 0x10, 0x00}));
  for (size_t i = 3; i < w.size(); ++i) EXPECT_EQ(head(w[i], 1), (Bytes{0x05}));
  EXPECT_GE(w.size() - 3, 2u);
  EXPECT_GE(r.flash.lastBusyPolls(), 2u);
  EXPECT_EQ(r.dev.memory()[0x1000], 0xFF);
  EXPECT_EQ(r.dev.memory()[0x1FFF], 0xFF);
}

TEST(W25qFlash, ProgramSplitsAtPageBoundary) {
  Rig r;
  Bytes data(16);
  for (size_t i = 0; i < 16; ++i) data[i] = uint8_t(i);
  ASSERT_EQ(r.program(0x0000F8, data), cn::Status::Ok);

  std::vector<Bytes> pp;
  const auto& w = r.bus.windows();
  for (size_t i = 0; i < w.size(); ++i) {
    if (w[i][0] == 0x02) {
      pp.push_back(w[i]);
      ASSERT_GE(i, 2u);
      EXPECT_EQ(w[i - 2], (Bytes{0x06}));  // WREN, then the WEL check, then PP
      EXPECT_EQ(head(w[i - 1], 1), (Bytes{0x05}));
    }
  }
  ASSERT_EQ(pp.size(), 2u);
  EXPECT_EQ(head(pp[0], 4), (Bytes{0x02, 0x00, 0x00, 0xF8}));
  EXPECT_EQ(pp[0].size(), 12u);
  EXPECT_EQ(head(pp[1], 4), (Bytes{0x02, 0x00, 0x01, 0x00}));
  EXPECT_EQ(pp[1].size(), 12u);
  EXPECT_EQ(r.read(0x0000F8, 16), data);
  EXPECT_EQ(r.dev.memory()[0x000000], 0xFF);  // no wrap to the page start
}

TEST(W25qFlash, Program600BytesUsesThreePages) {
  Rig r;
  Bytes data(600);
  for (size_t i = 0; i < data.size(); ++i) data[i] = uint8_t(i * 7);
  ASSERT_EQ(r.program(0x000010, data), cn::Status::Ok);
  std::vector<size_t> sizes;
  for (const auto& w : r.bus.windows()) {
    if (w[0] == 0x02) sizes.push_back(w.size() - 4);
  }
  EXPECT_EQ(sizes, (std::vector<size_t>{240, 256, 104}));
  EXPECT_EQ(r.read(0x000010, 600), data);
}

TEST(W25qFlash, ZeroLengthProgramIsNoTraffic) {
  Rig r;
  EXPECT_EQ(r.flash.program(0x10, cn::ByteSpan()), cn::Status::Ok);
  EXPECT_TRUE(r.bus.windows().empty());
}

TEST(W25qFlash, OutOfRangeRejectedWithoutTraffic) {
  Rig r;
  Bytes d(4, 0x11);
  EXPECT_EQ(r.program(W25qFakeDevice::kSize - 2, d), cn::Status::InvalidArg);
  EXPECT_EQ(r.flash.eraseSector(W25qFakeDevice::kSize), cn::Status::InvalidArg);
  Bytes out(4);
  EXPECT_EQ(r.flash.read(W25qFakeDevice::kSize - 2, cn::MutableByteSpan(out.data(), 4)),
            cn::Status::InvalidArg);
  EXPECT_TRUE(r.bus.windows().empty());
}

TEST(W25qFlash, ProgramVerifiedOk) {
  Rig r;
  Bytes d(100, 0xA5);
  EXPECT_EQ(r.flash.programVerified(0x300, cn::ByteSpan(d.data(), d.size())), cn::Status::Ok);
}

TEST(W25qFlash, ProgramVerifiedCatchesUnprogrammableBit) {
  Rig r;
  r.dev.memory()[0x2000] = 0x00;  // NOR cannot turn 0 back into 1 without an erase
  const uint8_t one[1] = {0xFF};
  EXPECT_EQ(r.flash.programVerified(0x2000, cn::ByteSpan(one)), cn::Status::VerifyFailed);
}

TEST(W25qFlash, WelNotSetIsBusError) {
  Rig r;
  // Chip ignores WREN while busy; stuck-busy with WEL clear shows that.
  w25q_model_set_stuck_busy(&r.dev.model(), true);
  Bytes d(1, 0x55);
  EXPECT_EQ(r.program(0, d), cn::Status::BusError);
  EXPECT_EQ(r.dev.memory()[0], 0xFF);
}

TEST(W25qFlash, LastBusyPollsResetOnFailedOperation) {
  Rig r;
  ASSERT_EQ(r.flash.eraseSector(0), cn::Status::Ok);
  ASSERT_GE(r.flash.lastBusyPolls(), 2u);
  w25q_model_set_stuck_busy(&r.dev.model(), true);  // WREN ignored, WEL stays 0
  Bytes d(1, 0x55);
  EXPECT_EQ(r.program(0, d), cn::Status::BusError);
  EXPECT_EQ(r.flash.lastBusyPolls(), 0u);
}

TEST(W25qFlash, StuckBusyTimesOutAtMaxTpp) {
  Rig r;
  r.dev.armWelThenStick();  // WEL=1 and BUSY=1 so the wait loop is reached
  Bytes d(1, 0x55);
  const uint64_t t0 = r.clock.nowUs();
  EXPECT_EQ(r.program(0, d), cn::Status::Timeout);
  const uint64_t elapsed = r.clock.nowUs() - t0;
  EXPECT_GE(elapsed, 3000u);
  EXPECT_LT(elapsed, 3050u);
}

TEST(W25qFlash, StuckBusyEraseTimesOutAtMaxTse) {
  Rig r;
  r.dev.armWelThenStick();
  const uint64_t t0 = r.clock.nowUs();
  EXPECT_EQ(r.flash.eraseSector(0), cn::Status::Timeout);
  const uint64_t elapsed = r.clock.nowUs() - t0;
  EXPECT_GE(elapsed, 400000u);
  EXPECT_LT(elapsed, 401000u);
}

TEST(W25qFlash, ReadEndingAtCapacityIsOk) {
  Rig r;
  const uint32_t last = W25qFakeDevice::kSize - 16;
  for (uint32_t i = 0; i < 16; ++i) r.dev.memory()[last + i] = uint8_t(0xA0 + i);
  const Bytes got = r.read(last, 16);
  for (uint32_t i = 0; i < 16; ++i) EXPECT_EQ(got[i], uint8_t(0xA0 + i));
}

TEST(W25qFlash, ProgramEndingAtCapacityIsOk) {
  Rig r;
  const uint32_t last = W25qFakeDevice::kSize - cn::W25qFlash::kPageSize;
  Bytes d(cn::W25qFlash::kPageSize, 0x3C);
  EXPECT_EQ(r.program(last, d), cn::Status::Ok);
  EXPECT_EQ(r.read(last, d.size()), d);
}

TEST(W25qFlash, ReadIsOneWindow) {
  Rig r;
  for (uint32_t i = 0; i < 300; ++i) r.dev.memory()[0x123 + i] = uint8_t(i);
  const Bytes got = r.read(0x000123, 300);
  ASSERT_EQ(r.bus.windows().size(), 1u);
  EXPECT_EQ(head(r.bus.windows()[0], 4), (Bytes{0x03, 0x00, 0x01, 0x23}));
  EXPECT_EQ(r.bus.windows()[0].size(), 304u);
  for (uint32_t i = 0; i < 300; ++i) ASSERT_EQ(got[i], uint8_t(i));
}

}  // namespace
