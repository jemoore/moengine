// Fingerprints of file contents.

#ifndef MOENGINE_ASSETS_CONTENT_HASH_H_
#define MOENGINE_ASSETS_CONTENT_HASH_H_

#include <array>
#include <compare>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace moengine {

// 128 bits, so different contents practically never share a hash by accident.
// It does not protect against someone who does it on purpose.
struct ContentHash {
  std::array<uint8_t, 16> bytes = {};

  // 32 lower-case hexadecimal digits.
  std::string ToString() const;

  friend auto operator<=>(const ContentHash&, const ContentHash&) = default;
};

// The same on every platform. Files depend on it, so it must never change.
ContentHash HashContent(std::string_view content);

// Hashes a list of values. The boundaries count: "ab", "c" differs from "a",
// "bc".
class ContentHasher {
 public:
  ContentHasher();
  ~ContentHasher();
  ContentHasher(const ContentHasher&) = delete;
  ContentHasher& operator=(const ContentHasher&) = delete;

  ContentHasher& Add(std::string_view value);
  ContentHasher& Add(uint64_t value);
  ContentHasher& Add(const ContentHash& value);

  // Of everything added so far.
  ContentHash Finish() const;

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace moengine

#endif  // MOENGINE_ASSETS_CONTENT_HASH_H_
