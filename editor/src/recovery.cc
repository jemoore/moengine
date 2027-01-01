#include "moengine/editor/recovery.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <functional>
#include <utility>

#include "moengine/core/json.h"

namespace moengine {
namespace {

constexpr std::string_view kDirectory = ".moengine/recovery/";
constexpr std::string_view kEnding = ".json";
constexpr std::string_view kFormat = "moengine.recovery";
constexpr int kVersion = 1;

std::string PathOf(const Uuid& id) {
  return std::format("{}{}{}", kDirectory, id.ToString(), kEnding);
}

StatusOr<std::string> TextOf(const Json& json, const char* name) {
  const auto it = json.find(name);
  if (it == json.end() || !it->is_string()) {
    return Status(StatusCode::kInvalidArgument,
                  std::format("\"{}\" must be text", name));
  }
  return it->get<std::string>();
}

StatusOr<RecoveryCopy> Decode(const Uuid& id, std::string_view file) {
  MO_ASSIGN_OR_RETURN(const Json json, ParseJson(file));
  if (!json.is_object() || json.value("format", Json()) != Json(kFormat) ||
      json.value("version", Json()) != Json(kVersion)) {
    return Status(StatusCode::kInvalidArgument,
                  "this is not a recovery copy of this version");
  }
  RecoveryCopy copy{.id = id};
  MO_ASSIGN_OR_RETURN(copy.scene, TextOf(json, "scene"));
  MO_ASSIGN_OR_RETURN(copy.base, TextOf(json, "base"));
  MO_ASSIGN_OR_RETURN(copy.text, TextOf(json, "text"));
  const Json time = json.value("time", Json());
  // Until the year 9999, which is the last one that can be printed.
  constexpr int64_t kEnd = 253'402'300'800;
  if (!time.is_number_integer() || time < 0 || time >= kEnd) {
    return Status(StatusCode::kInvalidArgument, "\"time\" is wrong");
  }
  copy.time = std::chrono::sys_seconds(
      std::chrono::seconds(time.get<std::chrono::seconds::rep>()));
  return copy;
}

}  // namespace

Status WriteRecoveryCopy(const FileSystem& files, const RecoveryCopy& copy) {
  const Json json = {{"format", kFormat},
                     {"version", kVersion},
                     {"scene", copy.scene},
                     {"time", int64_t{copy.time.time_since_epoch().count()}},
                     {"base", copy.base},
                     {"text", copy.text}};
  MO_ASSIGN_OR_RETURN(const std::string file,
                      WriteJson(json, JsonStyle::kCompact));
  return files.WriteFile(PathOf(copy.id), file);
}

StatusOr<RecoveryCopy> ReadRecoveryCopy(const FileSystem& files,
                                        const Uuid& id) {
  const std::string path = PathOf(id);
  MO_ASSIGN_OR_RETURN(const bool exists, files.Exists(path));
  if (!exists) {
    return Status(StatusCode::kNotFound,
                  "there is no recovery copy " + id.ToString());
  }
  MO_ASSIGN_OR_RETURN(const std::string file, files.ReadFile(path));
  StatusOr<RecoveryCopy> copy = Decode(id, file);
  if (!copy.ok()) return copy.status().WithContext(path);
  return copy;
}

Status RemoveRecoveryCopy(const FileSystem& files, const Uuid& id) {
  return files.RemoveFile(PathOf(id));
}

StatusOr<std::vector<RecoveryCopy>> ListRecoveryCopies(
    const FileSystem& files) {
  std::vector<RecoveryCopy> copies;
  MO_ASSIGN_OR_RETURN(const bool exists, files.Exists(kDirectory));
  if (!exists) return copies;
  MO_ASSIGN_OR_RETURN(const std::vector<std::string> paths,
                      files.ListFiles(kDirectory));
  for (const std::string& path : paths) {
    std::string_view name = path;
    if (!name.starts_with(kDirectory) || !name.ends_with(kEnding)) continue;
    name.remove_prefix(kDirectory.size());
    name.remove_suffix(kEnding.size());
    const StatusOr<Uuid> id = Uuid::Parse(name);
    if (!id.ok()) continue;
    StatusOr<RecoveryCopy> copy = ReadRecoveryCopy(files, *id);
    if (copy.ok()) copies.push_back(*std::move(copy));
  }
  std::ranges::stable_sort(copies, std::greater(), &RecoveryCopy::time);
  return copies;
}

std::string FormatRecoveryTime(std::chrono::sys_seconds time) {
  return std::format("{:%FT%T}Z", time);
}

}  // namespace moengine
