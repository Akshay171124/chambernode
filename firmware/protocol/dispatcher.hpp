#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "hal/span.hpp"
#include "protocol/device_services.hpp"
#include "protocol/frame.hpp"

namespace cn {

// Turns one decoded request into one encoded response frame.
//
// Retry dedup: a single-entry cache keyed on (seq, request CRC). The host is
// stop-and-wait, so only the most recent request can ever be retried. A hit
// replays the stored bytes and does not touch the services again.
class Dispatcher {
 public:
  explicit Dispatcher(DeviceServices& services) : services_(services) {}

  // `reqCrc` is the received CRC (FrameParser::frameCrc()). Returns the bytes
  // written to `out`.
  // Precondition: out.size >= kMaxEncodedFrame. If not, returns 0 without
  // executing anything or touching the cache or the duplicate counter.
  size_t handle(const Frame& req, uint16_t reqCrc, MutableByteSpan out);

  uint32_t duplicatesServed() const { return duplicates_; }

 private:
  void execute(const Frame& req, Frame& resp);

  DeviceServices& services_;
  std::array<uint8_t, kMaxEncodedFrame> cache_{};
  size_t cacheLen_ = 0;
  uint8_t cacheSeq_ = 0;
  uint16_t cacheCrc_ = 0;
  bool cacheValid_ = false;
  uint32_t duplicates_ = 0;
};

}  // namespace cn
