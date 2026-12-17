#include <gtest/gtest.h>

#include <algorithm>
#include <string>

#include "app/storage_core.hpp"
#include "fakes/fake_clock.hpp"
#include "fakes/fake_sinks.hpp"
#include "fakes/fake_spi_bus.hpp"
#include "fakes/w25q_fake_device.hpp"

namespace {

using cn::CommsMessage;
using cn::JobKind;
using cn::Status;

// Flips one bit of every byte returned by a Read Data (0x03) command, so a
// program that landed correctly still fails its read-back compare. This
// depends on W25qFlash using command 0x03 for its read-back (not Fast Read
// 0x0B); if the driver changes, the test fails loudly rather than passing.
class CorruptingReadDevice : public FakeSpiDevice {
 public:
  explicit CorruptingReadDevice(FakeSpiDevice& inner) : inner_(inner) {}
  void select() override {
    index_ = 0;
    isRead_ = false;
    inner_.select();
  }
  uint8_t exchange(uint8_t mosi) override {
    if (index_ == 0) isRead_ = (mosi == 0x03);
    uint8_t miso = inner_.exchange(mosi);
    if (isRead_ && index_ >= 4) miso ^= 0x01;
    ++index_;
    return miso;
  }
  void deselect() override { inner_.deselect(); }

 private:
  FakeSpiDevice& inner_;
  size_t index_ = 0;
  bool isRead_ = false;
};

struct Rig {
  FakeClock clock;
  FakeSpiBus spi;
  W25qFakeDevice flashDev{clock};
  cn::W25qFlash flash{spi, clock};
  FakeSink<CommsMessage> comms;
  cn::StorageCore core{flash, comms};

  Rig() { spi.attach(flashDev); }
};

TEST(StorageCore, ReadFlashIdJob) {
  Rig r;
  r.core.handle({JobKind::ReadFlashId, 3, 0});
  ASSERT_EQ(r.comms.posted.size(), 1u);
  const auto& m = r.comms.posted[0];
  EXPECT_EQ(m.kind, CommsMessage::Kind::JobResult);
  EXPECT_EQ(m.result.token, 3);
  EXPECT_EQ(m.result.status, Status::Ok);
  EXPECT_EQ(m.result.len, 3);
  EXPECT_EQ((std::array<uint8_t, 3>{m.result.data[0], m.result.data[1], m.result.data[2]}),
            (std::array<uint8_t, 3>{0xEF, 0x40, 0x16}));
}

TEST(StorageCore, ReadFlashIdWithNoChipIsRawFfs) {
  FakeClock clock;
  FakeSpiBus spi;  // no chip: MISO floats high
  cn::W25qFlash flash(spi, clock);
  FakeSink<CommsMessage> comms;
  cn::StorageCore core(flash, comms);
  core.handle({JobKind::ReadFlashId, 1, 0});
  ASSERT_EQ(comms.posted.size(), 1u);
  EXPECT_EQ(comms.posted[0].result.status, Status::Ok);
  EXPECT_EQ(comms.posted[0].result.data[0], 0xFF);
}

TEST(StorageCore, SelfTestWritesPatternAcrossPageBoundary) {
  Rig r;
  auto& mem = r.flashDev.memory();
  // Dirty the whole test sector so only a real erase leaves 0xFF behind.
  std::fill(mem.begin() + cn::kSelfTestSector, mem.begin() + cn::kSelfTestSector + 4096, 0x00);

  r.core.handle({JobKind::FlashSelfTest, 4, 0});
  ASSERT_EQ(r.comms.posted.size(), 1u);
  EXPECT_EQ(r.comms.posted[0].result.status, Status::Ok);
  EXPECT_EQ(r.comms.posted[0].result.len, 0);

  ASSERT_EQ(cn::kSelfTestAddr / 256, 0x3FF0u);
  ASSERT_EQ((cn::kSelfTestAddr + cn::kSelfTestLen) / 256, 0x3FF1u);
  for (uint32_t i = 0; i < cn::kSelfTestLen; ++i) {
    EXPECT_EQ(mem[cn::kSelfTestAddr + i], static_cast<uint8_t>((i * 7 + 3) & 0xFF)) << "offset " << i;
  }
  EXPECT_EQ(mem[0x3FF0DF], 0xFF);
  EXPECT_EQ(mem[0x3FF120], 0xFF);
  EXPECT_EQ(mem[cn::kSelfTestSector], 0xFF);
  EXPECT_EQ(mem[cn::kSelfTestSector + 4095], 0xFF);
}

TEST(StorageCore, SelfTestChecksJedecBeforeErasing) {
  FakeClock clock;
  FakeSpiBus spi;  // no chip
  cn::W25qFlash flash(spi, clock);
  FakeSink<CommsMessage> comms;
  cn::StorageCore core(flash, comms);

  core.handle({JobKind::FlashSelfTest, 5, 0});
  ASSERT_EQ(comms.posted.size(), 1u);
  EXPECT_EQ(comms.posted[0].result.status, Status::WrongDevice);
  ASSERT_EQ(spi.windows().size(), 1u);  // only the JEDEC read; no erase was sent
  EXPECT_EQ(spi.windows()[0].front(), 0x9F);
  EXPECT_EQ(clock.nowUs(), 0u);
}

TEST(StorageCore, SelfTestJobOkAndVerifyFailure) {
  Rig ok;
  ok.core.handle({JobKind::FlashSelfTest, 1, 0});
  EXPECT_EQ(ok.comms.posted[0].result.status, Status::Ok);

  FakeClock clock;
  FakeSpiBus spi;
  W25qFakeDevice dev(clock);
  CorruptingReadDevice bad(dev);
  spi.attach(bad);
  cn::W25qFlash flash(spi, clock);
  FakeSink<CommsMessage> comms;
  cn::StorageCore core(flash, comms);
  core.handle({JobKind::FlashSelfTest, 2, 0});
  ASSERT_EQ(comms.posted.size(), 1u);
  EXPECT_EQ(comms.posted[0].result.token, 2);
  EXPECT_EQ(comms.posted[0].result.status, Status::VerifyFailed);
}

TEST(StorageCore, FullSinkIsCountedAndCoreKeepsWorking) {
  Rig r;
  r.comms.accept = false;
  EXPECT_EQ(r.core.droppedPosts(), 0u);
  r.core.boot();
  EXPECT_EQ(r.core.droppedPosts(), 1u);
  r.core.handle({JobKind::FlashSelfTest, 1, 0});
  EXPECT_EQ(r.core.droppedPosts(), 2u);
  EXPECT_EQ(r.flashDev.memory()[cn::kSelfTestAddr], 3);  // the job still ran

  r.comms.accept = true;
  r.core.handle({JobKind::ReadFlashId, 2, 0});
  EXPECT_EQ(r.core.droppedPosts(), 2u);
  ASSERT_EQ(r.comms.posted.size(), 1u);
  EXPECT_EQ(r.comms.posted[0].result.status, Status::Ok);
}

TEST(StorageCore, BootLogsFlashInit) {
  Rig r;
  r.core.boot();
  ASSERT_EQ(r.comms.posted.size(), 1u);
  EXPECT_EQ(r.comms.posted[0].kind, CommsMessage::Kind::Log);
  EXPECT_EQ(std::string(r.comms.posted[0].log.text.data()), "w25q jedec=EF4016 ok");

  FakeClock clock;
  FakeSpiBus spi;
  cn::W25qFlash flash(spi, clock);
  FakeSink<CommsMessage> comms;
  cn::StorageCore core(flash, comms);
  core.boot();
  ASSERT_EQ(comms.posted.size(), 1u);
  EXPECT_EQ(std::string(comms.posted[0].log.text.data()), "w25q error=WrongDevice");
}

TEST(StorageCore, UnknownJobKindForThisOwnerIsInvalidArg) {
  Rig r;
  r.core.handle({JobKind::SetI2cSpeed, 8, 400000});
  ASSERT_EQ(r.comms.posted.size(), 1u);
  EXPECT_EQ(r.comms.posted[0].result.token, 8);
  EXPECT_EQ(r.comms.posted[0].result.status, Status::InvalidArg);
  EXPECT_TRUE(r.spi.windows().empty());
}

}  // namespace
