#include "protocol/cobs.hpp"

namespace cn {

size_t cobsEncode(ByteSpan in, MutableByteSpan out) {
  if (out.size == 0) return 0;
  size_t w = 1;         // next write index; out[0] is the first code placeholder
  size_t codeIdx = 0;   // where the current block's code byte goes
  size_t run = 0;       // data bytes in the current block (0..254)

  for (size_t i = 0; i < in.size; ++i) {
    const uint8_t b = in[i];
    if (b == 0) {
      out[codeIdx] = static_cast<uint8_t>(run + 1);
      if (w >= out.size) return 0;
      codeIdx = w++;
      run = 0;
    } else {
      if (w >= out.size) return 0;
      out[w++] = b;
      ++run;
      // A full block only needs a successor if more input follows; otherwise
      // it is the canonical ending (no empty 0x01 block).
      if (run == 254 && i + 1 < in.size) {
        out[codeIdx] = 0xFF;
        if (w >= out.size) return 0;
        codeIdx = w++;
        run = 0;
      }
    }
  }
  out[codeIdx] = static_cast<uint8_t>(run + 1);
  return w;
}

CobsError cobsDecode(ByteSpan in, MutableByteSpan out, size_t& outLen) {
  outLen = 0;
  if (in.size == 0) return CobsError::Truncated;
  size_t r = 0;
  size_t w = 0;
  while (r < in.size) {
    const uint8_t code = in[r++];
    if (code == 0) return CobsError::ZeroInInput;
    const size_t n = static_cast<size_t>(code) - 1;
    if (n > in.size - r) return CobsError::Truncated;
    if (n > out.size - w) return CobsError::OutputTooSmall;
    for (size_t k = 0; k < n; ++k) {
      if (in[r + k] == 0) return CobsError::ZeroInInput;
      out[w + k] = in[r + k];
    }
    r += n;
    w += n;
    // 0xFF = 254 data bytes with no implied zero; otherwise an implied zero
    // follows unless this was the last block.
    if (code != 0xFF && r < in.size) {
      if (w >= out.size) return CobsError::OutputTooSmall;
      out[w++] = 0;
    }
  }
  outLen = w;
  return CobsError::Ok;
}

}  // namespace cn
