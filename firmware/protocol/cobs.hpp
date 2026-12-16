#pragma once

#include <cstddef>
#include <cstdint>

#include "hal/span.hpp"

namespace cn {

// Worst case: one code byte per 254 input bytes, plus one for the first block.
// The 0x00 frame delimiter is not included.
constexpr size_t cobsMaxEncodedSize(size_t n) { return n + n / 254 + 1; }

enum class CobsError : uint8_t { Ok, ZeroInInput, Truncated, OutputTooSmall };

// Encodes `in` into `out` (no delimiter) in canonical form: a final run of
// exactly 254 non-zero bytes ends the encoding with no empty 0x01 block after
// it. Empty input encodes to {0x01}. Returns bytes written, or 0 if `out` is
// too small (a valid encoding is never empty, so 0 is unambiguous).
size_t cobsEncode(ByteSpan in, MutableByteSpan out);

// Decodes `in` (no delimiter). Also accepts the non-canonical form, e.g. a
// trailing 0x01 block after a full 254-byte run. `outLen` is set to the bytes
// written (0 on error).
CobsError cobsDecode(ByteSpan in, MutableByteSpan out, size_t& outLen);

}  // namespace cn
