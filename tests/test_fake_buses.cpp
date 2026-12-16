#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "fakes/fake_clock.hpp"
#include "fakes/fake_i2c_bus.hpp"
#include "fakes/fake_spi_bus.hpp"

using Log = std::vector<std::string>;

namespace {

// Register-file style device at one address: first written byte selects a
// register, reads return consecutive register values.
class RegDevice : public FakeI2cDevice {
 public:
  explicit RegDevice(uint8_t addr) : addr_(addr) {
    for (int i = 0; i < 256; ++i) regs[i] = static_cast<uint8_t>(i);
  }
  bool connect(uint8_t addr, bool read) override {
    if (addr != addr_) return false;
    first_ = !read;
    return true;
  }
  bool write(uint8_t b) override {
    if (first_) {
      ptr_ = b;
      first_ = false;
    } else {
      regs[ptr_++] = b;
    }
    return true;
  }
  uint8_t read() override { return regs[ptr_++]; }
  void stop() override { ++stops; }
  uint8_t regs[256];
  int stops = 0;

 private:
  uint8_t addr_;
  uint8_t ptr_ = 0;
  bool first_ = false;
};

}  // namespace

TEST(FakeI2cBus, AbsentAddressNacks) {
  FakeI2cBus bus;
  const uint8_t d[] = {0x00};
  EXPECT_EQ(bus.write(0x50, cn::ByteSpan(d), true), cn::Status::Nack);
  EXPECT_EQ(bus.log(), (Log{"Start", "Address write: 50", "NACK", "Stop"}));
}

TEST(FakeI2cBus, WriteLogsDataAndAcks) {
  FakeI2cBus bus;
  RegDevice dev(0x76);
  bus.attach(dev);
  const uint8_t d[] = {0xD0, 0x0A};
  EXPECT_EQ(bus.write(0x76, cn::ByteSpan(d), true), cn::Status::Ok);
  EXPECT_EQ(bus.log(), (Log{"Start", "Address write: 76", "ACK", "Data write: D0", "ACK",
                            "Data write: 0A", "ACK", "Stop"}));
  EXPECT_EQ(dev.stops, 1);
}

TEST(FakeI2cBus, ReadNacksLastByte) {
  FakeI2cBus bus;
  RegDevice dev(0x76);
  bus.attach(dev);
  uint8_t rx[2] = {};
  EXPECT_EQ(bus.read(0x76, cn::MutableByteSpan(rx)), cn::Status::Ok);
  EXPECT_EQ(rx[0], 0x00);
  EXPECT_EQ(rx[1], 0x01);
  EXPECT_EQ(bus.log(), (Log{"Start", "Address read: 76", "ACK", "Data read: 00", "ACK",
                            "Data read: 01", "NACK", "Stop"}));
}

TEST(FakeI2cBus, WriteReadUsesRepeatedStart) {
  FakeI2cBus bus;
  RegDevice dev(0x76);
  bus.attach(dev);
  const uint8_t tx[] = {0xD0};
  uint8_t rx[1] = {};
  EXPECT_EQ(bus.writeRead(0x76, cn::ByteSpan(tx), cn::MutableByteSpan(rx)), cn::Status::Ok);
  EXPECT_EQ(rx[0], 0xD0);
  EXPECT_EQ(bus.log(), (Log{"Start", "Address write: 76", "ACK", "Data write: D0", "ACK",
                            "Start repeat", "Address read: 76", "ACK", "Data read: D0", "NACK",
                            "Stop"}));
}

TEST(FakeI2cBus, WriteWithoutStopLeavesBusOpen) {
  FakeI2cBus bus;
  RegDevice dev(0x76);
  bus.attach(dev);
  const uint8_t tx[] = {0xD0};
  uint8_t rx[1] = {};
  EXPECT_EQ(bus.write(0x76, cn::ByteSpan(tx), false), cn::Status::Ok);
  EXPECT_EQ(bus.read(0x76, cn::MutableByteSpan(rx)), cn::Status::Ok);
  const Log expected{"Start", "Address write: 76", "ACK", "Data write: D0", "ACK",
                     "Start repeat", "Address read: 76", "ACK", "Data read: D0", "NACK", "Stop"};
  EXPECT_EQ(bus.log(), expected);
}

TEST(FakeI2cBus, OnlyMatchingDeviceAcks) {
  FakeI2cBus bus;
  RegDevice a(0x76), b(0x77);
  bus.attach(a);
  bus.attach(b);
  uint8_t rx[1] = {};
  EXPECT_EQ(bus.read(0x77, cn::MutableByteSpan(rx)), cn::Status::Ok);
  EXPECT_EQ(a.stops, 0);
  EXPECT_EQ(b.stops, 1);
}

TEST(FakeI2cBus, RecordsFrequencyAndRecoverCalls) {
  FakeI2cBus bus;
  EXPECT_EQ(bus.setFrequency(400000), cn::Status::Ok);
  EXPECT_EQ(bus.frequencyHz(), 400000u);
  uint8_t pulses = 7;
  EXPECT_EQ(bus.recover(pulses), cn::Status::Ok);
  EXPECT_EQ(pulses, 0);
  EXPECT_EQ(bus.recoverCalls(), 1);
}

TEST(FakeClock, AdvancesAndNotifiesListeners) {
  FakeClock clock;
  uint32_t seen = 0;
  clock.onAdvance([&](uint32_t us) { seen += us; });
  clock.sleepUs(10);
  clock.advanceUs(5);
  EXPECT_EQ(clock.nowUs(), 15u);
  EXPECT_EQ(seen, 15u);
}

namespace {
class EchoSpi : public FakeSpiDevice {
 public:
  void select() override { ++selects; }
  uint8_t exchange(uint8_t mosi) override { return static_cast<uint8_t>(mosi + 1); }
  void deselect() override { ++deselects; }
  int selects = 0, deselects = 0;
};
}  // namespace

TEST(FakeSpiBus, NoDeviceReadsFF) {
  FakeSpiBus bus;
  uint8_t rx[3] = {};
  bus.select();
  EXPECT_EQ(bus.read(cn::MutableByteSpan(rx)), cn::Status::Ok);
  bus.deselect();
  EXPECT_EQ(rx[0], 0xFF);
  EXPECT_EQ(rx[2], 0xFF);
}

TEST(FakeSpiBus, WindowsRecordMosiPerChipSelect) {
  FakeSpiBus bus;
  EchoSpi dev;
  bus.attach(dev);
  const uint8_t a[] = {0x9F};
  const uint8_t b[] = {0x05, 0x00};
  uint8_t rx[2] = {};
  bus.select();
  EXPECT_EQ(bus.write(cn::ByteSpan(a)), cn::Status::Ok);
  bus.deselect();
  bus.select();
  EXPECT_EQ(bus.transfer(cn::ByteSpan(b), cn::MutableByteSpan(rx)), cn::Status::Ok);
  bus.deselect();
  ASSERT_EQ(bus.windows().size(), 2u);
  EXPECT_EQ(bus.windows()[0], (std::vector<uint8_t>{0x9F}));
  EXPECT_EQ(bus.windows()[1], (std::vector<uint8_t>{0x05, 0x00}));
  EXPECT_EQ(rx[0], 0x06);
  EXPECT_EQ(dev.selects, 2);
  EXPECT_EQ(dev.deselects, 2);
}

TEST(FakeSpiBus, ReadSendsFillByte) {
  FakeSpiBus bus;
  uint8_t rx[2] = {};
  bus.select();
  EXPECT_EQ(bus.read(cn::MutableByteSpan(rx), 0xA5), cn::Status::Ok);
  bus.deselect();
  EXPECT_EQ(bus.windows()[0], (std::vector<uint8_t>{0xA5, 0xA5}));
}

TEST(FakeSpiBus, TransferSizeMismatchIsInvalidArg) {
  FakeSpiBus bus;
  const uint8_t tx[] = {1, 2};
  uint8_t rx[1] = {};
  EXPECT_EQ(bus.transfer(cn::ByteSpan(tx), cn::MutableByteSpan(rx)), cn::Status::InvalidArg);
}
