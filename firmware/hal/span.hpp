#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace cn {

// Non-owning view of read-only bytes.
struct ByteSpan {
  const uint8_t* data = nullptr;
  size_t size = 0;

  constexpr ByteSpan() = default;
  constexpr ByteSpan(const uint8_t* d, size_t n) : data(d), size(n) {}
  template <size_t N>
  constexpr ByteSpan(const uint8_t (&a)[N]) : data(a), size(N) {}
  template <size_t N>
  constexpr ByteSpan(const std::array<uint8_t, N>& a) : data(a.data()), size(N) {}

  // `count` is clamped to the end; an offset past the end gives an empty span.
  constexpr ByteSpan subspan(size_t offset, size_t count) const {
    if (offset > size) offset = size;
    if (count > size - offset) count = size - offset;
    return ByteSpan(data + offset, count);
  }
  constexpr const uint8_t& operator[](size_t i) const { return data[i]; }
  constexpr const uint8_t* begin() const { return data; }
  constexpr const uint8_t* end() const { return data + size; }
};

// Non-owning view of writable bytes; converts implicitly to ByteSpan.
struct MutableByteSpan {
  uint8_t* data = nullptr;
  size_t size = 0;

  constexpr MutableByteSpan() = default;
  constexpr MutableByteSpan(uint8_t* d, size_t n) : data(d), size(n) {}
  template <size_t N>
  constexpr MutableByteSpan(uint8_t (&a)[N]) : data(a), size(N) {}
  template <size_t N>
  constexpr MutableByteSpan(std::array<uint8_t, N>& a) : data(a.data()), size(N) {}

  constexpr operator ByteSpan() const { return ByteSpan(data, size); }

  constexpr MutableByteSpan subspan(size_t offset, size_t count) const {
    if (offset > size) offset = size;
    if (count > size - offset) count = size - offset;
    return MutableByteSpan(data + offset, count);
  }
  constexpr uint8_t& operator[](size_t i) const { return data[i]; }
  constexpr uint8_t* begin() const { return data; }
  constexpr uint8_t* end() const { return data + size; }
};

}  // namespace cn
