#include "moengine/core/json.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <utility>
#include <vector>

namespace moengine {
namespace {

Status Invalid(std::string message) {
  return Status(StatusCode::kInvalidArgument, std::move(message));
}

// The library quotes the text around an error, even if it is not valid UTF-8.
// Messages have to be, since they may end up in JSON themselves.
Status InvalidText(const Json::exception& error) {
  const std::string quoted =
      Json(error.what()).dump(-1, ' ', false, Json::error_handler_t::replace);
  return Invalid(Json::parse(quoted).get<std::string>());
}

Status TooDeep() {
  return Invalid(
      std::format("JSON is nested deeper than {} levels", kMaxJsonDepth));
}

// Builds a document from the events of the library's parser. The library can do
// that too, but takes quadratic time as soon as it has to report repeated keys.
//
// The library calls these functions by name. Returning false stops it.
class JsonBuilder {
 public:
  // Valid if parsing succeeded.
  Json TakeRoot() { return std::move(root_); }
  // Valid if it failed.
  const Status& status() const { return status_; }

  // NOLINTBEGIN(readability-identifier-naming)
  bool null() { return Add(nullptr); }
  bool boolean(bool value) { return Add(value); }
  bool number_integer(int64_t value) { return Add(value); }
  bool number_unsigned(uint64_t value) { return Add(value); }
  bool number_float(double value, const std::string& /*text*/) {
    return Add(value);
  }
  bool string(std::string& value) { return Add(std::move(value)); }
  bool binary(Json::binary_t& /*value*/) {
    return Fail(Invalid("JSON has no binary values"));
  }

  bool start_object(size_t /*size*/) { return Open(Json::object()); }
  bool key(std::string& name) {
    const auto [it, is_new] = open_.back()->emplace(name, nullptr);
    if (!is_new) return Fail(Invalid(std::format("repeated key \"{}\"", name)));
    member_ = &*it;
    return true;
  }
  bool end_object() { return Close(); }

  bool start_array(size_t /*size*/) { return Open(Json::array()); }
  bool end_array() { return Close(); }

  bool parse_error(size_t /*position*/, const std::string& /*token*/,
                   const Json::exception& error) {
    return Fail(InvalidText(error));
  }
  // NOLINTEND(readability-identifier-naming)

 private:
  // Returns where the value now is. The address stays valid while the value is
  // open, since nothing is added to its parent until it is closed.
  Json* Place(Json value) {
    if (open_.empty()) {
      root_ = std::move(value);
      return &root_;
    }
    Json& parent = *open_.back();
    if (parent.is_array()) {
      parent.push_back(std::move(value));
      return &parent.back();
    }
    *member_ = std::move(value);
    return member_;
  }

  bool Add(Json value) {
    Place(std::move(value));
    return true;
  }
  bool Open(Json value) {
    if (open_.size() >= kMaxJsonDepth) return Fail(TooDeep());
    open_.push_back(Place(std::move(value)));
    return true;
  }
  bool Close() {
    open_.pop_back();
    return true;
  }
  bool Fail(Status status) {
    status_ = std::move(status);
    return false;
  }

  Json root_;
  std::vector<Json*> open_;  // Unfinished objects and arrays, outermost first.
  Json* member_ = nullptr;   // Value of the last key in the innermost object.
  Status status_;
};

// Finds values that JSON cannot represent, and documents that could not be
// read back.
Status CheckWritable(const Json& value, int depth) {
  if (value.is_number_float() && !std::isfinite(value.get<double>())) {
    return Invalid("JSON cannot represent NaN or infinity");
  }
  if (value.is_structured()) {
    if (depth >= kMaxJsonDepth) {
      return TooDeep();
    }
    for (const Json& child : value) {
      MO_RETURN_IF_ERROR(CheckWritable(child, depth + 1));
    }
  }
  return OkStatus();
}

}  // namespace

StatusOr<Json> ParseJson(std::string_view text) {
  JsonBuilder builder;
  try {
    if (!Json::sax_parse(text, &builder)) return builder.status();
  } catch (const Json::exception& error) {
    return InvalidText(error);
  }
  return builder.TakeRoot();
}

StatusOr<std::string> WriteJson(const Json& value, JsonStyle style) {
  MO_RETURN_IF_ERROR(CheckWritable(value, 0));
  try {
    if (style == JsonStyle::kCompact) return value.dump();
    return value.dump(/*indent=*/2) + "\n";
  } catch (const Json::exception& error) {
    return Invalid(error.what());
  }
}

}  // namespace moengine
