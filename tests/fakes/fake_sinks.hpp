#pragma once

#include <vector>

#include "app/ports.hpp"

// Records every posted value. `accept = false` models a full queue.
template <class T>
class FakeSink : public cn::Sink<T> {
 public:
  bool accept = true;
  std::vector<T> posted;

  bool post(const T& v) override {
    if (!accept) return false;
    posted.push_back(v);
    return true;
  }
};

// Single-slot mailbox the test fills directly. Empty until set().
template <class T>
class FakeMailbox : public cn::MailboxReader<T> {
 public:
  void set(const T& v) {
    value_ = v;
    has_ = true;
  }
  bool peek(T& out) const override {
    if (!has_) return false;
    out = value_;
    return true;
  }

 private:
  T value_{};
  bool has_ = false;
};
