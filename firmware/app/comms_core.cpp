#include "app/comms_core.hpp"

#include "protocol/log_frame.hpp"

namespace cn {

void CommsCore::writeAll(ByteSpan data) {
  size_t sent = 0;
  while (sent < data.size) sent += serial_.write(data.subspan(sent, data.size - sent));
}

void CommsCore::serviceRx() {
  uint8_t rx[64];
  for (;;) {
    const size_t n = serial_.read(MutableByteSpan(rx));
    if (n == 0) return;
    for (size_t i = 0; i < n; ++i) {
      if (!parser_.push(rx[i])) continue;
      const size_t len = dispatcher_.handle(parser_.frame(), parser_.frameCrc(), MutableByteSpan(tx_));
      if (len != 0) writeAll(ByteSpan(tx_.data(), len));
    }
  }
}

void CommsCore::onMessage(const CommsMessage& m) {
  if (m.kind == CommsMessage::Kind::JobResult) {
    const size_t len = dispatcher_.complete(m.result, MutableByteSpan(tx_));
    if (len != 0) writeAll(ByteSpan(tx_.data(), len));
    return;
  }
  const size_t len = encodeLogFrame(logSeq_++, m.log.level, m.log.text.data(), MutableByteSpan(tx_));
  if (len == 0) {
    ++encodeFailures_;
    return;
  }
  writeAll(ByteSpan(tx_.data(), len));
}

void CommsCore::poll() {
  const size_t len = dispatcher_.poll(MutableByteSpan(tx_));
  if (len != 0) writeAll(ByteSpan(tx_.data(), len));
}

}  // namespace cn
