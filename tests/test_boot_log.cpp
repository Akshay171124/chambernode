#include <gtest/gtest.h>

#include "app/boot_log.hpp"
#include "drivers/w25q_flash.hpp"
#include "hal/status.hpp"
#include "protocol/log_frame.hpp"

namespace {

using cn::BootLogLine;
using cn::LogLevel;
using cn::Status;

// The simulation boot checks grep the serial log for these exact strings.

TEST(BootLog, I2cRecoveredIsWarnWithPulseCount) {
  const BootLogLine l = cn::i2cRecoveryLine(Status::Ok, 5);
  EXPECT_EQ(l.level, LogLevel::Warn);
  EXPECT_STREQ(l.text.data(), "i2c recovered pulses=5");
  EXPECT_STREQ(cn::i2cRecoveryLine(Status::Ok, 0).text.data(), "i2c recovered pulses=0");
  EXPECT_STREQ(cn::i2cRecoveryLine(Status::Ok, 255).text.data(), "i2c recovered pulses=255");
}

TEST(BootLog, I2cRecoveryFailureIsErrorWithStatusName) {
  const BootLogLine l = cn::i2cRecoveryLine(Status::BusError, 9);
  EXPECT_EQ(l.level, LogLevel::Error);
  EXPECT_STREQ(l.text.data(), "i2c recover error=BusError");
}

TEST(BootLog, SensorOkShowsChipId) {
  const BootLogLine l = cn::sensorInitLine(Status::Ok, 0x60);
  EXPECT_EQ(l.level, LogLevel::Info);
  EXPECT_STREQ(l.text.data(), "bme280 id=0x60 ok");
  EXPECT_STREQ(cn::sensorInitLine(Status::Ok, 0x58).text.data(), "bme280 id=0x58 ok");
}

TEST(BootLog, SensorFailureShowsStatusName) {
  const BootLogLine l = cn::sensorInitLine(Status::Nack, 0);
  EXPECT_EQ(l.level, LogLevel::Error);
  EXPECT_STREQ(l.text.data(), "bme280 error=Nack");
  EXPECT_STREQ(cn::sensorInitLine(Status::WrongDevice, 0).text.data(), "bme280 error=WrongDevice");
}

TEST(BootLog, FlashOkShowsJedecInUpperCaseHex) {
  cn::JedecId id;
  id.manufacturer = 0xEF;
  id.memoryType = 0x40;
  id.capacity = 0x16;
  const BootLogLine l = cn::flashInitLine(Status::Ok, id);
  EXPECT_EQ(l.level, LogLevel::Info);
  EXPECT_STREQ(l.text.data(), "w25q jedec=EF4016 ok");
}

TEST(BootLog, FlashFailureShowsStatusName) {
  cn::JedecId id;
  id.manufacturer = 0xFF;
  id.memoryType = 0xFF;
  id.capacity = 0xFF;
  const BootLogLine l = cn::flashInitLine(Status::WrongDevice, id);
  EXPECT_EQ(l.level, LogLevel::Error);
  EXPECT_STREQ(l.text.data(), "w25q error=WrongDevice");
}

TEST(BootLog, EveryStatusNameFits) {
  // The longest status name must not be truncated by the fixed buffer.
  EXPECT_STREQ(cn::sensorInitLine(Status::NotInitialized, 0).text.data(),
               "bme280 error=NotInitialized");
  EXPECT_STREQ(cn::i2cRecoveryLine(Status::NotInitialized, 0).text.data(),
               "i2c recover error=NotInitialized");
}

}  // namespace
