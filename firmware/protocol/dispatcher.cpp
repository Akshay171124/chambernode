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

void setBusy(Frame& resp) { setError(resp, ErrorCode::Busy); }

void putU32(Frame& resp, size_t at, uint32_t v) {
  for (size_t i = 0; i < 4; ++i) resp.payload[at + i] = static_cast<uint8_t>(v >> (8 * i));
}

}  // namespace

Dispatcher::Outcome Dispatcher::defer(const Frame& req, uint16_t reqCrc, JobKind kind,
                                      uint32_t arg, Frame& resp) {
  if (pending_.active) {
    if (req.seq == pending_.seq && reqCrc == pending_.crc) {
      ++duplicates_;  // host retry of the running job: one execution, one reply
      return Outcome::NoReply;
    }
    setBusy(resp);
    return Outcome::ReplyNoCache;
  }
  if (++nextToken_ == 0) nextToken_ = 1;  // 8-bit counter, skips 0
  if (!services_.submit(Job{kind, nextToken_, arg})) {
    setBusy(resp);
    return Outcome::ReplyNoCache;
  }
  pending_ = Pending{true, req.seq, reqCrc, req.cmd, nextToken_, clock_.nowUs()};
  return Outcome::NoReply;
}

Dispatcher::Outcome Dispatcher::execute(const Frame& req, uint16_t reqCrc, Frame& resp) {
  resp.payload[0] = static_cast<uint8_t>(ErrorCode::Ok);
  resp.len = 1;

  switch (static_cast<Cmd>(req.cmd)) {
    case Cmd::Ping:
      // Response is status + echo, which must fit in kMaxPayload.
      if (req.len > kMaxPayload - 1) {
        setError(resp, ErrorCode::BadLength);
        return Outcome::Reply;
      }
      std::copy_n(req.payload.begin(), req.len, resp.payload.begin() + 1);
      resp.len = static_cast<uint16_t>(1 + req.len);
      return Outcome::Reply;

    case Cmd::ReadSensor: {
      if (req.len != 0) {
        setError(resp, ErrorCode::BadLength);
        return Outcome::Reply;
      }
      SensorSample s;
      const Status st = services_.readSensor(s);
      if (st != Status::Ok) {
        setDeviceError(resp, st);
        return Outcome::Reply;
      }
      putU32(resp, 1, static_cast<uint32_t>(s.temperatureCentiC));
      putU32(resp, 5, s.pressurePaQ24_8);
      resp.payload[9] = s.variant;
      resp.len = 10;
      return Outcome::Reply;
    }

    case Cmd::ReadFlashId:
    case Cmd::FlashSelfTest:
    case Cmd::I2cRecover: {
      if (req.len != 0) {
        setError(resp, ErrorCode::BadLength);
        return Outcome::Reply;
      }
      const Cmd c = static_cast<Cmd>(req.cmd);
      const JobKind kind = c == Cmd::ReadFlashId     ? JobKind::ReadFlashId
                           : c == Cmd::FlashSelfTest ? JobKind::FlashSelfTest
                                                     : JobKind::I2cRecover;
      return defer(req, reqCrc, kind, 0, resp);
    }

    case Cmd::SetI2cSpeed: {
      if (req.len != 4) {
        setError(resp, ErrorCode::BadLength);
        return Outcome::Reply;
      }
      const uint32_t hz = static_cast<uint32_t>(req.payload[0]) |
                          (static_cast<uint32_t>(req.payload[1]) << 8) |
                          (static_cast<uint32_t>(req.payload[2]) << 16) |
                          (static_cast<uint32_t>(req.payload[3]) << 24);
      if (hz != 100000u && hz != 400000u) {
        setError(resp, ErrorCode::InvalidArgument);
        return Outcome::Reply;
      }
      return defer(req, reqCrc, JobKind::SetI2cSpeed, hz, resp);
    }

    case Cmd::Log:  // device-to-host only; not a request
    default:
      setError(resp, ErrorCode::UnknownCommand);
      return Outcome::Reply;
  }
}

// Encodes `resp` into `out` and caches it under the request's (seq, CRC).
size_t Dispatcher::finish(const Frame& resp, uint16_t reqCrc, MutableByteSpan out) {
  const size_t n = encodeFrame(resp, out);
  if (n == 0) return 0;  // unreachable given the precondition; never cache a failure

  std::copy_n(out.data, n, cache_.begin());
  cacheLen_ = n;
  cacheSeq_ = resp.seq;
  cacheCrc_ = reqCrc;
  cachedAtUs_ = clock_.nowUs();  // after execute(): a slow command does not eat the window
  cacheValid_ = true;
  return n;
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
  const Outcome o = execute(req, reqCrc, resp);
  if (o == Outcome::NoReply) return 0;
  // Busy is not cached: a retry after the running job finishes must be able to run.
  if (o == Outcome::ReplyNoCache) return encodeFrame(resp, out);
  return finish(resp, reqCrc, out);
}

size_t Dispatcher::complete(const JobResult& r, MutableByteSpan out) {
  if (!pending_.active || r.token != pending_.token) return 0;
  if (out.size < kMaxEncodedFrame) return 0;  // keep pending; the caller may retry

  Frame resp;
  resp.seq = pending_.seq;
  resp.cmd = static_cast<uint8_t>(pending_.cmd | kResponseFlag);
  if (r.status != Status::Ok) {
    setDeviceError(resp, r.status);
  } else {
    const size_t n = std::min<size_t>(r.len, r.data.size());
    resp.payload[0] = static_cast<uint8_t>(ErrorCode::Ok);
    std::copy_n(r.data.begin(), n, resp.payload.begin() + 1);
    resp.len = static_cast<uint16_t>(1 + n);
  }
  const uint16_t crc = pending_.crc;
  pending_.active = false;
  return finish(resp, crc, out);
}

size_t Dispatcher::poll(MutableByteSpan out) {
  if (!pending_.active) return 0;
  if ((clock_.nowUs() - pending_.startedAtUs) < uint64_t{kDeferredTimeoutMs} * 1000) return 0;
  if (out.size < kMaxEncodedFrame) return 0;

  Frame resp;
  resp.seq = pending_.seq;
  resp.cmd = static_cast<uint8_t>(pending_.cmd | kResponseFlag);
  setDeviceError(resp, Status::Timeout);
  const uint16_t crc = pending_.crc;
  pending_.active = false;
  return finish(resp, crc, out);
}

}  // namespace cn
