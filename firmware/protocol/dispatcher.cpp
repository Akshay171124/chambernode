#include "protocol/dispatcher.hpp"

#include <algorithm>

#include "protocol/commands.hpp"

namespace cn {

namespace {

void setError(Frame& resp, ErrorCode code) {
  resp.payload[0] = static_cast<uint8_t>(code);
  resp.len = 1;
}

void setDeviceError(Frame& resp, Status s) {
  resp.payload[0] = static_cast<uint8_t>(ErrorCode::DeviceError);
  resp.payload[1] = static_cast<uint8_t>(s);
  resp.len = 2;
}

void putU32(Frame& resp, size_t at, uint32_t v) {
  for (size_t i = 0; i < 4; ++i) resp.payload[at + i] = static_cast<uint8_t>(v >> (8 * i));
}

}  // namespace

void Dispatcher::execute(const Frame& req, Frame& resp) {
  resp.payload[0] = static_cast<uint8_t>(ErrorCode::Ok);
  resp.len = 1;

  switch (static_cast<Cmd>(req.cmd)) {
    case Cmd::Ping:
      // Response is status + echo, which must fit in kMaxPayload.
      if (req.len > kMaxPayload - 1) return setError(resp, ErrorCode::BadLength);
      std::copy_n(req.payload.begin(), req.len, resp.payload.begin() + 1);
      resp.len = static_cast<uint16_t>(1 + req.len);
      return;

    case Cmd::ReadSensor: {
      if (req.len != 0) return setError(resp, ErrorCode::BadLength);
      SensorSample s;
      const Status st = services_.readSensor(s);
      if (st != Status::Ok) return setDeviceError(resp, st);
      putU32(resp, 1, static_cast<uint32_t>(s.temperatureCentiC));
      putU32(resp, 5, s.pressurePaQ24_8);
      resp.payload[9] = s.variant;
      resp.len = 10;
      return;
    }

    case Cmd::ReadFlashId: {
      if (req.len != 0) return setError(resp, ErrorCode::BadLength);
      std::array<uint8_t, 3> id{};
      const Status st = services_.readFlashId(id);
      if (st != Status::Ok) return setDeviceError(resp, st);
      std::copy(id.begin(), id.end(), resp.payload.begin() + 1);
      resp.len = 4;
      return;
    }

    case Cmd::FlashSelfTest: {
      if (req.len != 0) return setError(resp, ErrorCode::BadLength);
      const Status st = services_.flashSelfTest();
      if (st != Status::Ok) setDeviceError(resp, st);
      return;
    }

    case Cmd::SetI2cSpeed: {
      if (req.len != 4) return setError(resp, ErrorCode::BadLength);
      const uint32_t hz = static_cast<uint32_t>(req.payload[0]) |
                          (static_cast<uint32_t>(req.payload[1]) << 8) |
                          (static_cast<uint32_t>(req.payload[2]) << 16) |
                          (static_cast<uint32_t>(req.payload[3]) << 24);
      if (hz != 100000u && hz != 400000u) return setError(resp, ErrorCode::InvalidArgument);
      const Status st = services_.setI2cSpeed(hz);
      if (st != Status::Ok) setDeviceError(resp, st);
      return;
    }

    case Cmd::I2cRecover: {
      if (req.len != 0) return setError(resp, ErrorCode::BadLength);
      uint8_t pulses = 0;
      const Status st = services_.recoverI2c(pulses);
      if (st != Status::Ok) return setDeviceError(resp, st);
      resp.payload[1] = pulses;
      resp.len = 2;
      return;
    }

    case Cmd::Log:  // device-to-host only; not a request
    default:
      return setError(resp, ErrorCode::UnknownCommand);
  }
}

size_t Dispatcher::handle(const Frame& req, uint16_t reqCrc, MutableByteSpan out) {
  // Checked first so a refusal changes no state: no service call, no cache
  // update, no duplicate count. Otherwise a retry would re-run side effects.
  if (out.size < kMaxEncodedFrame) return 0;

  // Unsigned subtraction: correct across a wrap of the 64-bit microsecond count.
  const bool fresh = (clock_.nowUs() - cachedAtUs_) < uint64_t{kDedupWindowMs} * 1000;
  if (cacheValid_ && fresh && req.seq == cacheSeq_ && reqCrc == cacheCrc_) {
    std::copy_n(cache_.begin(), cacheLen_, out.data);
    ++duplicates_;
    return cacheLen_;
  }

  Frame resp;
  resp.seq = req.seq;
  resp.cmd = static_cast<uint8_t>(req.cmd | kResponseFlag);
  execute(req, resp);

  const size_t n = encodeFrame(resp, out);
  if (n == 0) return 0;  // unreachable given the precondition; never cache a failure

  std::copy_n(out.data, n, cache_.begin());
  cacheLen_ = n;
  cacheSeq_ = req.seq;
  cacheCrc_ = reqCrc;
  cachedAtUs_ = clock_.nowUs();  // after execute(): a slow command does not eat the window
  cacheValid_ = true;
  return n;
}

}  // namespace cn
