#include "moengine/assets/content_hash.h"

#include <algorithm>

#include "moengine/core/check.h"

#define XXH_INLINE_ALL
#include <xxhash.h>

namespace moengine {
namespace {

ContentHash FromXxh(XXH128_hash_t hash) {
  XXH128_canonical_t canonical;
  XXH128_canonicalFromHash(&canonical, hash);
  ContentHash result;
  static_assert(sizeof(canonical.digest) == sizeof(result.bytes));
  std::ranges::copy(canonical.digest, result.bytes.begin());
  return result;
}

}  // namespace

std::string ContentHash::ToString() const {
  constexpr std::string_view kDigits = "0123456789abcdef";
  std::string text;
  for (const uint8_t byte : bytes) {
    text += kDigits[byte >> 4];
    text += kDigits[byte & 15];
  }
  return text;
}

ContentHash HashContent(std::string_view content) {
  return FromXxh(XXH3_128bits(content.data(), content.size()));
}

struct ContentHasher::State {
  XXH3_state_t xxh;
};

ContentHasher::ContentHasher() : state_(std::make_unique<State>()) {
  XXH3_INITSTATE(&state_->xxh);
  MO_CHECK(XXH3_128bits_reset(&state_->xxh) == XXH_OK, "cannot start a hash");
}

ContentHasher::~ContentHasher() = default;

ContentHasher& ContentHasher::Add(std::string_view value) {
  Add(uint64_t{value.size()});
  MO_CHECK(
      XXH3_128bits_update(&state_->xxh, value.data(), value.size()) == XXH_OK,
      "cannot hash");
  return *this;
}

ContentHasher& ContentHasher::Add(uint64_t value) {
  std::array<uint8_t, 8> bytes;
  for (size_t i = 0; i < bytes.size(); ++i) {
    bytes[i] = static_cast<uint8_t>(value >> (8 * i));
  }
  MO_CHECK(
      XXH3_128bits_update(&state_->xxh, bytes.data(), bytes.size()) == XXH_OK,
      "cannot hash");
  return *this;
}

ContentHasher& ContentHasher::Add(const ContentHash& value) {
  return Add(std::string_view(reinterpret_cast<const char*>(value.bytes.data()),
                              value.bytes.size()));
}

ContentHash ContentHasher::Finish() const {
  return FromXxh(XXH3_128bits_digest(&state_->xxh));
}

}  // namespace moengine
