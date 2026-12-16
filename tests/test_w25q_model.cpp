#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <vector>

#include "w25q/w25q_model.h"

namespace {

constexpr uint32_t kSize = 4u * 1024u * 1024u;

struct Flash {
  std::vector<uint8_t> mem = std::vector<uint8_t>(kSize);
  w25q_model_t m;
  Flash() { w25q_model_init(&m, mem.data(), kSize, 0xEF, 0x40, 0x16); }

  // One CS window; returns the MISO bytes (each taken before its MOSI byte).
  std::vector<uint8_t> xfer(std::initializer_list<uint8_t> out, size_t extra_reads = 0) {
    std::vector<uint8_t> in;
    w25q_model_cs_low(&m);
    for (const uint8_t b : out) {
      in.push_back(w25q_model_next_miso(&m));
      w25q_model_on_mosi(&m, b);
    }
    for (size_t i = 0; i < extra_reads; ++i) {
      in.push_back(w25q_model_next_miso(&m));
      w25q_model_on_mosi(&m, 0x00);
    }
    w25q_model_cs_high(&m);
    return in;
  }
  void wren() { xfer({0x06}); }
  uint8_t sr1() { return xfer({0x05, 0x00})[1]; }
  void program(uint32_t addr, const std::vector<uint8_t>& data) {
    w25q_model_cs_low(&m);
    for (const uint8_t b : {uint8_t{0x02}, uint8_t(addr >> 16), uint8_t(addr >> 8), uint8_t(addr)}) {
      w25q_model_on_mosi(&m, b);
    }
    for (const uint8_t b : data) w25q_model_on_mosi(&m, b);
    w25q_model_cs_high(&m);
  }
  void erase(uint32_t addr) { xfer({0x20, uint8_t(addr >> 16), uint8_t(addr >> 8), uint8_t(addr)}); }
  std::vector<uint8_t> read(uint32_t addr, size_t n) {
    auto in = xfer({0x03, uint8_t(addr >> 16), uint8_t(addr >> 8), uint8_t(addr)}, n);
    return std::vector<uint8_t>(in.begin() + 4, in.end());
  }
};

}  // namespace

TEST(W25qModel, JedecId) {
  Flash f;
  const auto in = f.xfer({0x9F}, 4);
  EXPECT_EQ(in, (std::vector<uint8_t>{0xFF, 0xEF, 0x40, 0x16, 0xFF}));
}

TEST(W25qModel, WrenSetsWel) {
  Flash f;
  EXPECT_EQ(f.sr1(), 0x00);
  f.wren();
  EXPECT_EQ(f.sr1(), 0x02);
  f.xfer({0x04});
  EXPECT_EQ(f.sr1(), 0x00);
}

TEST(W25qModel, WelNotSetBeforeCsHigh) {
  Flash f;
  w25q_model_cs_low(&f.m);
  w25q_model_on_mosi(&f.m, 0x06);
  EXPECT_EQ(w25q_model_sr1(&f.m), 0x00);
  w25q_model_cs_high(&f.m);
  EXPECT_EQ(w25q_model_sr1(&f.m), 0x02);
}

TEST(W25qModel, ProgramWithoutWrenIgnored) {
  Flash f;
  f.program(0x100, {0x00, 0x11});
  EXPECT_EQ(f.mem[0x100], 0xFF);
  EXPECT_EQ(f.sr1(), 0x00);
}

TEST(W25qModel, ProgramWithoutDataOrFullAddressIgnored) {
  Flash f;
  f.wren();
  f.xfer({0x02, 0x00, 0x01, 0x00});  // no data byte
  EXPECT_EQ(f.sr1(), 0x02);          // WEL unchanged, not busy
  f.xfer({0x02, 0x00, 0x01});        // incomplete address
  EXPECT_EQ(f.sr1(), 0x02);
  f.xfer({0x20, 0x00, 0x01});        // incomplete erase address
  EXPECT_EQ(f.sr1(), 0x02);
}

TEST(W25qModel, ProgramSetsBusyForTypicalTppThenClearsWel) {
  Flash f;
  f.wren();
  f.program(0x200, {0xA5});
  EXPECT_EQ(f.mem[0x200], 0xA5);
  EXPECT_EQ(f.sr1(), 0x03);
  EXPECT_EQ(w25q_model_busy_remaining_us(&f.m), 400u);
  w25q_model_advance_us(&f.m, 399);
  EXPECT_EQ(f.sr1(), 0x03);
  w25q_model_advance_us(&f.m, 1);
  EXPECT_EQ(f.sr1(), 0x00);
  EXPECT_EQ(w25q_model_busy_remaining_us(&f.m), 0u);
}

TEST(W25qModel, BusyClearsMidWindowWhilePollingRdsr1) {
  Flash f;
  f.wren();
  f.program(0x0, {0x00});
  w25q_model_cs_low(&f.m);
  w25q_model_on_mosi(&f.m, 0x05);
  EXPECT_EQ(w25q_model_next_miso(&f.m) & 1u, 1u);
  w25q_model_on_mosi(&f.m, 0x00);
  w25q_model_advance_us(&f.m, 400);
  EXPECT_EQ(w25q_model_next_miso(&f.m), 0x00);
  w25q_model_cs_high(&f.m);
}

TEST(W25qModel, ProgramIsAndOnly) {
  Flash f;
  f.wren();
  f.program(0x300, {0xF0});
  w25q_model_advance_us(&f.m, 400);
  f.wren();
  f.program(0x300, {0x0F});
  EXPECT_EQ(f.mem[0x300], 0x00);
}

TEST(W25qModel, ProgramWrapsWithinPage) {
  Flash f;
  std::vector<uint8_t> d;
  for (uint8_t i = 0; i < 16; ++i) d.push_back(i);
  f.wren();
  f.program(0x0000F8, d);
  for (uint32_t i = 0; i < 8; ++i) EXPECT_EQ(f.mem[0xF8 + i], i);
  for (uint32_t i = 0; i < 8; ++i) EXPECT_EQ(f.mem[i], 8 + i);
  EXPECT_EQ(f.mem[0x100], 0xFF);
}

TEST(W25qModel, ProgramOver256KeepsLast256) {
  Flash f;
  std::vector<uint8_t> d;
  for (uint32_t i = 0; i < 300; ++i) d.push_back(uint8_t(i));
  f.wren();
  f.program(0x400, d);
  // byte i lands at (i mod 256); bytes 256..299 overwrite 0..43
  for (uint32_t i = 0; i < 44; ++i) EXPECT_EQ(f.mem[0x400 + i], uint8_t(256 + i));
  for (uint32_t i = 44; i < 256; ++i) EXPECT_EQ(f.mem[0x400 + i], uint8_t(i));
  EXPECT_EQ(f.mem[0x500], 0xFF);
}

TEST(W25qModel, EraseClearsOnlyItsSector) {
  Flash f;
  for (uint32_t a : {0x0FFFu, 0x1000u, 0x1FFFu, 0x2000u}) f.mem[a] = 0x00;
  f.wren();
  f.erase(0x1234);
  EXPECT_EQ(f.mem[0x0FFF], 0x00);
  EXPECT_EQ(f.mem[0x1000], 0xFF);
  EXPECT_EQ(f.mem[0x1FFF], 0xFF);
  EXPECT_EQ(f.mem[0x2000], 0x00);
  EXPECT_EQ(w25q_model_busy_remaining_us(&f.m), 45000u);
  EXPECT_EQ(f.sr1(), 0x03);
  w25q_model_advance_us(&f.m, 45000);
  EXPECT_EQ(f.sr1(), 0x00);
}

TEST(W25qModel, EraseWithoutWrenIgnored) {
  Flash f;
  f.mem[0x1000] = 0x00;
  f.erase(0x1000);
  EXPECT_EQ(f.mem[0x1000], 0x00);
  EXPECT_EQ(f.sr1(), 0x00);
}

TEST(W25qModel, InstructionsIgnoredWhileBusy) {
  Flash f;
  f.wren();
  f.program(0x0, {0x12});
  f.program(0x10, {0x34});  // ignored (WEL is still 1 from the first WREN)
  f.erase(0x0);             // ignored
  f.xfer({0x04});           // WRDI ignored
  EXPECT_EQ(f.mem[0x10], 0xFF);
  EXPECT_EQ(f.mem[0x0], 0x12);
  EXPECT_EQ(f.sr1(), 0x03);
  const auto id = f.xfer({0x9F}, 3);
  EXPECT_EQ(id, (std::vector<uint8_t>{0xFF, 0xFF, 0xFF, 0xFF}));
  const auto rd = f.xfer({0x03, 0, 0, 0}, 1);
  EXPECT_EQ(rd.back(), 0xFF);
  w25q_model_advance_us(&f.m, 400);
  f.xfer({0x04});  // accepted now: WEL already cleared, no change
  f.wren();        // WREN is accepted after BUSY ends
  EXPECT_EQ(f.sr1(), 0x02);
}

TEST(W25qModel, StuckBusyNeverClears) {
  Flash f;
  w25q_model_set_stuck_busy(&f.m, true);
  EXPECT_EQ(f.sr1() & 1u, 1u);
  w25q_model_advance_us(&f.m, 10000000);
  EXPECT_EQ(f.sr1() & 1u, 1u);
  EXPECT_EQ(w25q_model_busy_remaining_us(&f.m), UINT32_MAX);
  w25q_model_set_stuck_busy(&f.m, false);
  EXPECT_EQ(f.sr1(), 0x00);
}

TEST(W25qModel, ReadWrapsAtEndOfMemory) {
  Flash f;
  f.mem[kSize - 2] = 0xA1;
  f.mem[kSize - 1] = 0xA2;
  f.mem[0] = 0xB0;
  f.mem[1] = 0xB1;
  EXPECT_EQ(f.read(kSize - 2, 4), (std::vector<uint8_t>{0xA1, 0xA2, 0xB0, 0xB1}));
}

TEST(W25qModel, ReadAutoIncrementsAndOpcodeByteIsFF) {
  Flash f;
  for (uint32_t i = 0; i < 4; ++i) f.mem[0x10 + i] = uint8_t(0x40 + i);
  const auto in = f.xfer({0x03, 0x00, 0x00, 0x10}, 4);
  EXPECT_EQ(in, (std::vector<uint8_t>{0xFF, 0xFF, 0xFF, 0xFF, 0x40, 0x41, 0x42, 0x43}));
}

TEST(W25qModel, WrenIgnoredWhileBusy) {
  Flash f;
  w25q_model_set_stuck_busy(&f.m, true);  // BUSY with WEL == 0
  f.wren();
  EXPECT_EQ(f.sr1(), 0x01);               // WEL still 0
  w25q_model_set_stuck_busy(&f.m, false);
  EXPECT_EQ(f.sr1(), 0x00);
}

TEST(W25qModel, ProgramAddressAtOrAboveSizeIsReducedModuloSize) {
  Flash f;
  f.wren();
  f.program(kSize + 0x10, {0x5A});
  EXPECT_EQ(f.mem[0x10], 0x5A);
}
