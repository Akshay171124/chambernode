#include "app/boot_log.hpp"

namespace cn {

namespace {

// Appends into a fixed buffer and always keeps it NUL-terminated; text that
// does not fit is dropped (the sizes are chosen so nothing ever is).
class LineWriter {
 public:
  explicit LineWriter(BootLogLine& line) : text_(line.text) {}

  LineWriter& str(const char* s) {
    while (*s != '\0' && len_ + 1 < text_.size()) text_[len_++] = *s++;
    text_[len_] = '\0';
    return *this;
  }

  LineWriter& dec(uint32_t v) {
    char s[11];  // "4294967295" + NUL, filled from the end
    size_t i = sizeof s - 1;
    s[i] = '\0';
    do {
      s[--i] = static_cast<char>('0' + v % 10);
      v /= 10;
    } while (v != 0);
    return str(&s[i]);
  }

  LineWriter& hex2(uint8_t v) {
    static constexpr char kDigits[] = "0123456789ABCDEF";
    const char s[3] = {kDigits[v >> 4], kDigits[v & 0x0F], '\0'};
    return str(s);
  }

 private:
  std::array<char, kBootLogTextSize>& text_;
  size_t len_ = 0;
};

}  // namespace

BootLogLine i2cRecoveryLine(Status st, uint8_t pulses) {
  BootLogLine line;
  LineWriter w(line);
  if (st == Status::Ok) {
    line.level = LogLevel::Warn;
    w.str("i2c recovered pulses=").dec(pulses);
  } else {
    line.level = LogLevel::Error;
    w.str("i2c recover error=").str(toString(st));
  }
  return line;
}

BootLogLine sensorInitLine(Status st, uint8_t chipId) {
  BootLogLine line;
  LineWriter w(line);
  if (st == Status::Ok) {
    line.level = LogLevel::Info;
    w.str("bme280 id=0x").hex2(chipId).str(" ok");
  } else {
    line.level = LogLevel::Error;
    w.str("bme280 error=").str(toString(st));
  }
  return line;
}

BootLogLine flashInitLine(Status st, const JedecId& id) {
  BootLogLine line;
  LineWriter w(line);
  if (st == Status::Ok) {
    line.level = LogLevel::Info;
    w.str("w25q jedec=").hex2(id.manufacturer).hex2(id.memoryType).hex2(id.capacity).str(" ok");
  } else {
    line.level = LogLevel::Error;
    w.str("w25q error=").str(toString(st));
  }
  return line;
}

}  // namespace cn
