#include "md5.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace moengine {
namespace {

// The names are those of RFC 1321, which defines all of this.
using State = std::array<uint32_t, 4>;

constexpr size_t kBlockBytes = 64;
constexpr std::array<std::array<int, 4>, 4> kShifts = {
    {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}}};

// In the RFC this is the table T.
const std::array<uint32_t, 64>& Constants() {
  static const std::array<uint32_t, 64> constants = [] {
    std::array<uint32_t, 64> result{};
    for (size_t i = 0; i < result.size(); ++i) {
      result.at(i) = static_cast<uint32_t>(
          std::floor(std::abs(std::sin(static_cast<double>(i + 1))) * 0x1p32));
    }
    return result;
  }();
  return constants;
}

uint32_t Byte(char c) { return static_cast<unsigned char>(c); }

void AddBlock(std::string_view block, State& state) {
  std::array<uint32_t, 16> words{};
  for (size_t i = 0; i < kBlockBytes; ++i) {
    words.at(i / 4) |= Byte(block[i]) << (8 * (i % 4));
  }
  const std::array<uint32_t, 64>& constants = Constants();
  auto [a, b, c, d] = state;
  for (uint32_t i = 0; i < 64; ++i) {
    uint32_t mixed = 0;
    uint32_t word = 0;
    if (i < 16) {
      mixed = (b & c) | (~b & d);
      word = i;
    } else if (i < 32) {
      mixed = (b & d) | (c & ~d);
      word = (5 * i + 1) % 16;
    } else if (i < 48) {
      mixed = b ^ c ^ d;
      word = (3 * i + 5) % 16;
    } else {
      mixed = c ^ (b | ~d);
      word = 7 * i % 16;
    }
    const uint32_t sum = a + mixed + constants.at(i) + words.at(word);
    a = d;
    d = c;
    c = b;
    b += std::rotl(sum, kShifts.at(i / 16).at(i % 4));
  }
  state = {state[0] + a, state[1] + b, state[2] + c, state[3] + d};
}

}  // namespace

std::string Md5(std::string_view data) {
  State state = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
  const uint64_t bits = uint64_t{8} * data.size();
  while (data.size() >= kBlockBytes) {
    AddBlock(data.substr(0, kBlockBytes), state);
    data.remove_prefix(kBlockBytes);
  }
  // The end: a one bit, zeros, and the length.
  std::string rest(data);
  rest += '\x80';
  while (rest.size() % kBlockBytes != kBlockBytes - 8) rest += '\0';
  for (int i = 0; i < 8; ++i) {
    rest += static_cast<char>((bits >> (8 * i)) & 0xff);
  }
  for (size_t i = 0; i < rest.size(); i += kBlockBytes) {
    AddBlock(std::string_view(rest).substr(i, kBlockBytes), state);
  }
  constexpr std::string_view kDigits = "0123456789abcdef";
  std::string result;
  for (const uint32_t word : state) {
    for (int i = 0; i < 4; ++i) {
      const uint32_t byte = (word >> (8 * i)) & 0xff;
      result += kDigits[byte >> 4];
      result += kDigits[byte & 15];
    }
  }
  return result;
}

}  // namespace moengine
