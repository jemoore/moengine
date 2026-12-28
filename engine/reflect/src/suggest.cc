#include "moengine/reflect/suggest.h"

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <vector>

namespace moengine {
namespace {

// Longer names come only from bad input, and comparing them would be slow.
constexpr size_t kMaxLength = 64;

char ToLower(char c) {
  return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

// How many characters to insert, delete or replace to turn a into b.
size_t EditDistance(std::string_view a, std::string_view b) {
  std::vector<size_t> row(b.size() + 1);
  std::iota(row.begin(), row.end(), size_t{0});
  for (size_t i = 0; i < a.size(); ++i) {
    size_t diagonal = row[0];
    row[0] = i + 1;
    for (size_t j = 0; j < b.size(); ++j) {
      const size_t replaced =
          diagonal + (ToLower(a[i]) == ToLower(b[j]) ? 0 : 1);
      diagonal = row[j + 1];
      row[j + 1] = std::min({replaced, row[j] + 1, row[j + 1] + 1});
    }
  }
  return row.back();
}

}  // namespace

std::string DidYouMean(std::string_view name,
                       std::span<const std::string_view> candidates) {
  if (name.size() > kMaxLength) return "";
  size_t best = name.size() / 3 + 1;  // The most that is still similar.
  std::string_view closest;
  for (const std::string_view candidate : candidates) {
    if (candidate.size() > kMaxLength) continue;
    const size_t distance = EditDistance(name, candidate);
    // Sharing nothing is not similar, which matters for very short names.
    if (distance >= std::max(name.size(), candidate.size())) continue;
    if (distance < best || (distance == best && closest.empty())) {
      best = distance;
      closest = candidate;
    }
  }
  if (closest.empty()) return "";
  return "; did you mean \"" + std::string(closest) + "\"?";
}

}  // namespace moengine
