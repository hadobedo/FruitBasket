#pragma once
#include "random-bytes.h"
namespace reader {
using rn::randomBytes;
template <size_t N> static std::string randomHex() {
  unsigned char b[N];
  if (randomBytes(nullptr, b, sizeof b))
    return {};
  std::string key;
  for (unsigned char c : b) {
    key += "0123456789abcdef"[c >> 4];
    key += "0123456789abcdef"[c & 15];
  }
  return key;
}
} // namespace reader
