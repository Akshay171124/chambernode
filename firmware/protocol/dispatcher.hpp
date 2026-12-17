#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "hal/clock.hpp"
#include "hal/span.hpp"
#include "protocol/device_services.hpp"
#include "protocol/frame.hpp"

namespace cn {

// Turns one decoded request into one encoded response frame.
//
// Retry dedup: a single-entry cache keyed on (seq, request CRC). The host is
// stop-and-wait, so only the most recent request can ever be retried. A hit
// replays the stored bytes and does not touch the services again, but only
// if the duplicate arrives within kDedupWindowMs of when that response was
// cached. Without the window, two separate CLI invocations that happen to pick
// the same random seq and send the same command and payload would get the
// first one's stale answer.
class Dispatcher {
 public:
  // A margin choice, not a datasheet value: it must exceed the host's retry
  // span (3 attempts x 500 ms by default = 1500 ms) so every real retry is
  // still inside the window.
  static constexpr uint32_t kDedupWindowMs = 2000;

  // A deferred job that has not completed after this long is answered with
  // DeviceError(Timeout) and its late result is discarded. Datasheet worst case
  // for the flash self-test is about 406 ms (computed: 400 + 2 x 3); 1000 ms
  // leaves margin and stays under the host's 3 x 500 ms retry span.
  static constexpr uint32_t kDeferredTimeoutMs = 1000;

  Dispatcher(DeviceServices& services, Clock& clock) : services_(services), clock_(clock) {}

  // `reqCrc` is the received CRC (FrameParser::frameCrc()). Returns the bytes
  // written to `out`: 0 when the request was deferred to a job, dropped as a
  // retry of the pending job, or refused.
  // Precondition: out.size >= kMaxEncodedFrame. If not, returns 0 without
  // executing anything or touching the cache or the duplicate counter.
  size_t handle(const Frame& req, uint16_t reqCrc, MutableByteSpan out);

  // Delivers a job result. Returns the reply frame length, or 0 if `r.token`
  // is not the pending token (stale, or the job already timed out).
  size_t complete(const JobResult& r, MutableByteSpan out);

  // Call periodically. Returns a Timeout reply for a pending job older than
  // kDeferredTimeoutMs, or 0.
  size_t poll(MutableByteSpan out);

  bool pending() const { return pending_.active; }

  uint32_t duplicatesServed() const { return duplicates_; }

 private:
  struct Pending {
    bool active = false;
    uint8_t seq = 0;
    uint16_t crc = 0;
    uint8_t cmd = 0;
    uint8_t token = 0;
    uint64_t startedAtUs = 0;
  };

  enum class Outcome : uint8_t { Reply, ReplyNoCache, NoReply };

  Outcome execute(const Frame& req, uint16_t reqCrc, Frame& resp);
  Outcome defer(const Frame& req, uint16_t reqCrc, JobKind kind, uint32_t arg, Frame& resp);
  size_t finish(const Frame& resp, uint16_t reqCrc, MutableByteSpan out);

  DeviceServices& services_;
  Clock& clock_;
  std::array<uint8_t, kMaxEncodedFrame> cache_{};
  size_t cacheLen_ = 0;
  uint8_t cacheSeq_ = 0;
  uint16_t cacheCrc_ = 0;
  uint64_t cachedAtUs_ = 0;
  bool cacheValid_ = false;
  uint32_t duplicates_ = 0;
  Pending pending_{};
  uint8_t nextToken_ = 0;
};

}  // namespace cn
