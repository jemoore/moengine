#include "moengine/core/json.h"

#include <cmath>
#include <format>
#include <optional>
#include <set>
#include <vector>

namespace moengine {
namespace {

// Checks nesting before parsing, without recursion.
bool IsTooDeep(std::string_view text) {
  int depth = 0;
  bool in_string = false;
  for (size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (in_string) {
      if (c == '\\') {
        ++i;  // Skip the escaped character, which may be a quote.
      } else if (c == '"') {
        in_string = false;
      }
    } else if (c == '"') {
      in_string = true;
    } else if (c == '{' || c == '[') {
      if (++depth > kMaxJsonDepth) return true;
    } else if (c == '}' || c == ']') {
      --depth;
    }
  }
  return false;
}

// Finds values that JSON cannot represent, and documents that could not be
// read back.
Status CheckWritable(const Json& value, int depth) {
  if (value.is_number_float() && !std::isfinite(value.get<double>())) {
    return Status(StatusCode::kInvalidArgument,
                  "JSON cannot represent NaN or infinity");
  }
  if (value.is_structured()) {
    if (depth >= kMaxJsonDepth) {
      return Status(
          StatusCode::kInvalidArgument,
          std::format("JSON is nested deeper than {} levels", kMaxJsonDepth));
    }
    for (const Json& child : value) {
      MO_RETURN_IF_ERROR(CheckWritable(child, depth + 1));
    }
  }
  return OkStatus();
}

}  // namespace

StatusOr<Json> ParseJson(std::string_view text) {
  if (IsTooDeep(text)) {
    return Status(
        StatusCode::kInvalidArgument,
        std::format("JSON is nested deeper than {} levels", kMaxJsonDepth));
  }

  std::vector<std::set<std::string>> open_objects;
  std::optional<std::string> repeated_key;
  const auto track_keys = [&](int /*depth*/, Json::parse_event_t event,
                              Json& parsed) {
    if (event == Json::parse_event_t::object_start) {
      open_objects.emplace_back();
    } else if (event == Json::parse_event_t::object_end) {
      open_objects.pop_back();
    } else if (event == Json::parse_event_t::key) {
      auto key = parsed.get<std::string>();
      if (!open_objects.back().insert(key).second && !repeated_key) {
        repeated_key = std::move(key);
      }
    }
    return true;
  };

  try {
    Json value = Json::parse(text, track_keys);
    if (repeated_key) {
      return Status(StatusCode::kInvalidArgument,
                    std::format("repeated key \"{}\"", *repeated_key));
    }
    return value;
  } catch (const Json::exception& error) {
    return Status(StatusCode::kInvalidArgument, error.what());
  }
}

StatusOr<std::string> WriteJson(const Json& value, JsonStyle style) {
  MO_RETURN_IF_ERROR(CheckWritable(value, 0));
  try {
    if (style == JsonStyle::kCompact) return value.dump();
    return value.dump(/*indent=*/2) + "\n";
  } catch (const Json::exception& error) {
    return Status(StatusCode::kInvalidArgument, error.what());
  }
}

}  // namespace moengine
