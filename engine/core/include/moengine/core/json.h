// JSON parsing and writing that reports errors as Status.
//
// Do not call Json::parse or Json::dump directly: they throw.

#ifndef MOENGINE_CORE_JSON_H_
#define MOENGINE_CORE_JSON_H_

#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

#include "moengine/core/status.h"

namespace moengine {

// Objects keep their keys sorted, so output is deterministic.
using Json = nlohmann::json;

// Deeper documents are rejected, because processing them recurses.
inline constexpr int kMaxJsonDepth = 128;

// Parses a complete UTF-8 document. Comments, trailing content and repeated
// keys are errors.
StatusOr<Json> ParseJson(std::string_view text);

enum class JsonStyle {
  kCompact,  // One line.
  kPretty,   // Two-space indent and a final newline, for files.
};

// Fails on NaN, infinity and invalid UTF-8, which JSON cannot represent.
StatusOr<std::string> WriteJson(const Json& value, JsonStyle style);

}  // namespace moengine

#endif  // MOENGINE_CORE_JSON_H_
