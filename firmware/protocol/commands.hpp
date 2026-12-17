#pragma once

#include <cstdint>

namespace cn {

// A response carries the request code with this bit set (cmd | 0x80).
constexpr uint8_t kResponseFlag = 0x80;

enum class Cmd : uint8_t {
  Ping = 0x01,
  ReadSensor = 0x02,
  ReadFlashId = 0x03,
  FlashSelfTest = 0x10,
  SetI2cSpeed = 0x11,
  I2cRecover = 0x12,
  // Unsolicited device-to-host range is 0x40-0x4F. Log is never a request.
  Log = 0x4F,
};

// First byte of every response payload.
enum class ErrorCode : uint8_t {
  Ok = 0x00,
  UnknownCommand = 0x01,
  BadLength = 0x02,
  InvalidArgument = 0x03,
  DeviceError = 0x04,  // payload[1] = uint8_t(cn::Status)
  Busy = 0x05,         // a deferred command is already running, or it could not be queued
};

}  // namespace cn
