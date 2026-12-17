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
