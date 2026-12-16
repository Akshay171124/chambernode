#pragma once

#include <vector>

#include "hal/gpio.hpp"

// Open-drain SDA/SCL pair, wired-AND: a line is low if anything drives it
// low, otherwise the pull-up makes it high. A stuck target holds SDA low until
// it has seen `releaseAfterPulses` SCL rising edges (-1 = never, 0 = free bus).
class FakeI2cLines {
 public:
  struct Event {
    bool isSda;
    bool rising;
    bool otherLevel;  // level of the other line when this edge happened
  };

  explicit FakeI2cLines(int releaseAfterPulses)
      : releaseAfterPulses_(releaseAfterPulses), sda_(*this, true), scl_(*this, false) {
    update();
  }
  FakeI2cLines(const FakeI2cLines&) = delete;
  FakeI2cLines& operator=(const FakeI2cLines&) = delete;

  cn::Gpio& sda() { return sda_; }
  cn::Gpio& scl() { return scl_; }
  const std::vector<Event>& events() const { return events_; }
  int sclRisingEdges() const { return sclRising_; }
  bool lastEdgeIsStop() const {
    return !events_.empty() && events_.back().isSda && events_.back().rising &&
           events_.back().otherLevel;
  }

 private:
  class Pin : public cn::Gpio {
   public:
    Pin(FakeI2cLines& owner, bool isSda) : owner_(owner), isSda_(isSda) {}
    void setOutput(bool level) override {
      latch_ = level;  // latch first, then enable the driver
      driving_ = true;
      owner_.update();
    }
    void setInput(cn::Pull) override {
      driving_ = false;
      owner_.update();
    }
    bool read() const override { return isSda_ ? owner_.sdaLevel_ : owner_.sclLevel_; }
    bool pullsLow() const { return driving_ && !latch_; }

   private:
    FakeI2cLines& owner_;
    bool isSda_;
    bool latch_ = true;
    bool driving_ = false;
  };

  void update() {
    // SCL first so a target reacting to an SCL edge is seen in the same step.
    setLevel(false, !scl_.pullsLow());
    setLevel(true, !(sda_.pullsLow() || targetHolds_));
  }
  void setLevel(bool isSda, bool level) {
    bool& cur = isSda ? sdaLevel_ : sclLevel_;
    if (cur == level) return;
    cur = level;
    events_.push_back({isSda, level, isSda ? sclLevel_ : sdaLevel_});
    if (!isSda && level) {
      ++sclRising_;
      if (releaseAfterPulses_ >= 0 && sclRising_ >= releaseAfterPulses_) targetHolds_ = false;
    }
  }

  int releaseAfterPulses_;
  bool targetHolds_ = releaseAfterPulses_ != 0;
  bool sdaLevel_ = true;
  bool sclLevel_ = true;
  int sclRising_ = 0;
  std::vector<Event> events_;
  Pin sda_;
  Pin scl_;
};
