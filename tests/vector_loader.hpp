#pragma once

#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#ifndef CHAMBERNODE_VECTORS_DIR
#error "CHAMBERNODE_VECTORS_DIR must point at tests/vectors"
#endif

namespace cn {

inline std::vector<uint8_t> hexToBytes(const std::string& hex) {
  if (hex.size() % 2 != 0) throw std::invalid_argument("odd-length hex string");
  auto nibble = [](char c) -> uint8_t {
    if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
    if (c >= 'a' && c <= 'f') return static_cast<uint8_t>(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return static_cast<uint8_t>(c - 'A' + 10);
    throw std::invalid_argument("bad hex digit");
  };
  std::vector<uint8_t> out;
  out.reserve(hex.size() / 2);
  for (size_t i = 0; i < hex.size(); i += 2) {
    out.push_back(static_cast<uint8_t>((nibble(hex[i]) << 4) | nibble(hex[i + 1])));
  }
  return out;
}

inline nlohmann::json loadVectors(const std::string& fileName) {
  const std::string path = std::string(CHAMBERNODE_VECTORS_DIR) + "/" + fileName;
  std::ifstream in(path);
  if (!in) throw std::runtime_error("cannot open vector file: " + path);
  return nlohmann::json::parse(in);
}

}  // namespace cn
