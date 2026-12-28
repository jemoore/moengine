#include "moengine/core/uuid.h"

#include <bit>
#include <cstring>
#include <random>

namespace moengine {
namespace {

constexpr size_t kTextLength = 36;

constexpr bool IsDashPosition(size_t index) {
  return index == 8 || index == 13 || index == 18 || index == 23;
}

// Returns the value of a hexadecimal digit, or -1.
constexpr int HexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

}  // namespace

Uuid Uuid::Random() {
  std::random_device device;
  std::array<uint8_t, 16> bytes;
  for (size_t i = 0; i < bytes.size(); i += 4) {
    const uint32_t word = device();
    std::memcpy(&bytes[i], &word, sizeof(word));
  }
  // Mark as version 4 (random), variant 1, per RFC 9562.
  bytes[6] = static_cast<uint8_t>((bytes[6] & 0x0F) | 0x40);
  bytes[8] = static_cast<uint8_t>((bytes[8] & 0x3F) | 0x80);
  return Uuid(bytes);
}

Uuid Uuid::Derive(const Uuid& space, const Uuid& name) {
  // The last step of SplitMix64, which spreads each bit over all others.
  const auto mix = [](uint64_t x) {
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9;
    x = (x ^ (x >> 27)) * 0x94d049bb133111eb;
    return x ^ (x >> 31);
  };
  uint64_t high = 0x9e3779b97f4a7c15;
  uint64_t low = 0xd1b54a32d192ed03;
  for (const Uuid* const input : {&space, &name}) {
    for (size_t half = 0; half < 2; ++half) {
      uint64_t word = 0;
      for (size_t i = 0; i < 8; ++i) {
        word = (word << 8) | input->bytes_[half * 8 + i];
      }
      high = mix(high ^ word) + low;
      low = mix(low + std::rotl(word, 32)) ^ high;
    }
  }
  std::array<uint8_t, 16> bytes = {};
  for (size_t i = 0; i < 8; ++i) {
    bytes[i] = static_cast<uint8_t>(high >> (56 - 8 * i));
    bytes[8 + i] = static_cast<uint8_t>(low >> (56 - 8 * i));
  }
  bytes[6] = static_cast<uint8_t>((bytes[6] & 0x0f) | 0x80);  // Version 8.
  bytes[8] = static_cast<uint8_t>((bytes[8] & 0x3f) | 0x80);  // Variant.
  return Uuid(bytes);
}

StatusOr<Uuid> Uuid::Parse(std::string_view text) {
  const auto malformed = [] {
    return Status(StatusCode::kInvalidArgument,
                  "malformed UUID; expected the form "
                  "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx");
  };
  if (text.size() != kTextLength) return malformed();

  std::array<uint8_t, 16> bytes = {};
  size_t digit_count = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    if (IsDashPosition(i)) {
      if (text[i] != '-') return malformed();
      continue;
    }
    const int value = HexValue(text[i]);
    if (value < 0) return malformed();
    uint8_t& byte = bytes[digit_count / 2];
    byte = static_cast<uint8_t>((byte << 4) | value);
    ++digit_count;
  }
  return Uuid(bytes);
}

std::string Uuid::ToString() const {
  constexpr std::string_view kDigits = "0123456789abcdef";
  std::string text;
  text.reserve(kTextLength);
  for (const uint8_t byte : bytes_) {
    if (IsDashPosition(text.size())) text.push_back('-');
    text.push_back(kDigits[byte >> 4]);
    text.push_back(kDigits[byte & 0x0F]);
  }
  return text;
}

}  // namespace moengine

size_t std::hash<moengine::Uuid>::operator()(
    const moengine::Uuid& uuid) const noexcept {
  const auto& bytes = uuid.bytes();
  return std::hash<std::string_view>()(std::string_view(
      reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}
