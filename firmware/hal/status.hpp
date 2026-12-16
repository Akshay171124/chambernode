#pragma once

#include <cstdint>

namespace cn {

enum class Status : uint8_t {
  Ok = 0,
  Nack = 1,
  Timeout = 2,
  BusError = 3,
  WrongDevice = 4,
  InvalidArg = 5,
  VerifyFailed = 6,
  NotInitialized = 7,
};

inline const char* toString(Status s) {
  switch (s) {
    case Status::Ok: return "Ok";
    case Status::Nack: return "Nack";
    case Status::Timeout: return "Timeout";
    case Status::BusError: return "BusError";
    case Status::WrongDevice: return "WrongDevice";
    case Status::InvalidArg: return "InvalidArg";
    case Status::VerifyFailed: return "VerifyFailed";
    case Status::NotInitialized: return "NotInitialized";
  }
  return "Unknown";
}

}  // namespace cn
