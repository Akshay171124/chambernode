#pragma once

namespace cn {

// Write side of a queue or mailbox. post() is non-blocking: false means the
// value was not stored (queue full), and the caller decides what that means.
template <class T>
class Sink {
 public:
  virtual ~Sink() = default;
  [[nodiscard]] virtual bool post(const T& v) = 0;
};

// Read side of a single-slot mailbox: peek() copies the latest value without
// consuming it; false while nothing has been posted yet.
template <class T>
class MailboxReader {
 public:
  virtual ~MailboxReader() = default;
  virtual bool peek(T& out) const = 0;
};

}  // namespace cn
