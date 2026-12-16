#pragma once

#include <cstddef>
#include <cstdint>

#include "hal/span.hpp"

namespace cn {

enum class LogLevel : uint8_t { Info = 0, Warn = 1, Error = 2 };

constexpr size_t kMaxLogText = 255;  // 1 level byte + 255 = kMaxPayload

// Encodes an unsolicited device-to-host Log frame (cmd 0x4F), payload
// [level, text...]. Text beyond 255 bytes is truncated. Returns bytes written,
// or 0 if `out` is too small.
size_t encodeLogFrame(uint8_t seq, LogLevel level, const char* text, MutableByteSpan out);

}  // namespace cn
