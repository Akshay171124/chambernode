#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "app/messages.hpp"
#include "hal/serial_port.hpp"
#include "protocol/dispatcher.hpp"
#include "protocol/frame_parser.hpp"

namespace cn {

// The logic of the comms task, free of any RTOS call so the host tests can
// drive it. The task wakes on RX data or a queue message and calls these.
class CommsCore {
 public:
  CommsCore(SerialPort& serial, Dispatcher& dispatcher, FrameParser& parser)
      : serial_(serial), dispatcher_(dispatcher), parser_(parser) {}

  // Reads until serial.read() returns 0, so several RX interrupts coalesced
  // into one wake-up lose nothing. Every frame is dispatched and answered.
  void serviceRx();
  // JobResult -> Dispatcher::complete (reply if it is the pending token);
  // Log -> an unsolicited Log frame.
  void onMessage(const CommsMessage& m);
  // Sends the Timeout reply of a deferred job that ran too long.
  void poll();

  uint8_t logSeq() const { return logSeq_; }
  // Frames that could not be encoded (a bug guard); never silently lost.
  uint32_t encodeFailures() const { return encodeFailures_; }

 private:
  // SerialPort::write may accept fewer bytes than offered: loop until all are in.
  void writeAll(ByteSpan data);

  SerialPort& serial_;
  Dispatcher& dispatcher_;
  FrameParser& parser_;
  std::array<uint8_t, kMaxEncodedFrame> tx_{};
  uint8_t logSeq_ = 0;
  uint32_t encodeFailures_ = 0;
};

}  // namespace cn
