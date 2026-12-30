#include "moengine/runtime/save_data.h"

#include <format>
#include <utility>

namespace moengine {
namespace {

constexpr const char* kFile = "save.json";
constexpr const char* kDamagedFile = "save.damaged.json";
constexpr const char* kFormat = "moengine.save";

}  // namespace

SaveData::SaveData(Logger& logger, const FileSystem* files)
    : logger_(logger), files_(files) {
  if (!files_) return;
  const Status status = Load();
  changed_ = false;
  if (status.ok() || status.code() == StatusCode::kNotFound) return;
  if (status.code() == StatusCode::kDataLoss) {
    logger_.Error("save", status.message(), {{"copy", kDamagedFile}});
    entries_.clear();
    bytes_ = 0;
    return;
  }
  logger_.Error("save", status.WithContext("nothing will be saved").message());
  files_ = nullptr;
}

Status SaveData::Load() {
  // The file has more than the values, but never twice as much.
  MO_ASSIGN_OR_RETURN(const std::string text,
                      files_->ReadFile(kFile, 2 * kMaxSaveBytes));
  const auto damaged = [&](std::string_view why) -> Status {
    // Without a copy, the next change would destroy what could be repaired.
    MO_RETURN_IF_ERROR(files_->WriteFile(kDamagedFile, text));
    return Status(StatusCode::kDataLoss,
                  std::format("{} is damaged: {}", kFile, why));
  };
  const StatusOr<Json> json = ParseJson(text);
  if (!json.ok()) return damaged(json.status().message());
  if (!json->is_object() || json->value("format", Json()) != kFormat ||
      !json->contains("values") || !(*json)["values"].is_object()) {
    return damaged("it has another format");
  }
  for (const auto& [key, value] : (*json)["values"].items()) {
    const Status status = Set(key, value);
    if (!status.ok()) return damaged(status.message());
  }
  return OkStatus();
}

Status SaveData::Set(std::string_view key, Json value) {
  if (key.empty()) {
    return Status(StatusCode::kInvalidArgument, "the key is empty");
  }
  if (value.is_null()) {
    Delete(key);
    return OkStatus();
  }
  MO_ASSIGN_OR_RETURN(
      const std::string text,
      WriteJson({{std::string(key), value}}, JsonStyle::kCompact));
  const auto it = entries_.find(key);
  const size_t before = it == entries_.end() ? 0 : it->second.bytes;
  if (bytes_ - before + text.size() > kMaxSaveBytes) {
    return Status(
        StatusCode::kResourceExhausted,
        std::format("a game can save at most {} KB", kMaxSaveBytes / 1024));
  }
  bytes_ += text.size() - before;
  entries_.insert_or_assign(
      std::string(key), Entry{.value = std::move(value), .bytes = text.size()});
  changed_ = true;
  return OkStatus();
}

const Json* SaveData::Get(std::string_view key) const {
  const auto it = entries_.find(key);
  return it == entries_.end() ? nullptr : &it->second.value;
}

void SaveData::Delete(std::string_view key) {
  const auto it = entries_.find(key);
  if (it == entries_.end()) return;
  bytes_ -= it->second.bytes;
  entries_.erase(it);
  changed_ = true;
}

// Without memory to write a file, terminating is all that is left.
// NOLINTNEXTLINE(bugprone-exception-escape)
SaveData::~SaveData() { Flush(); }

void SaveData::Flush() {
  if (!files_ || !changed_) return;
  const Status status = Write();
  changed_ = !status.ok();
  if (changed_ && !reported_) {
    logger_.Error("save", status.WithContext("cannot save").message());
  }
  reported_ = changed_;
}

Status SaveData::Write() const {
  Json values = Json::object();
  for (const auto& [key, entry] : entries_) values[key] = entry.value;
  MO_ASSIGN_OR_RETURN(
      const std::string text,
      WriteJson({{"format", kFormat}, {"values", std::move(values)}},
                JsonStyle::kCompact));
  return files_->WriteFile(kFile, text);
}

}  // namespace moengine
