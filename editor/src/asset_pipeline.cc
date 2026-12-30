#include "moengine/editor/asset_pipeline.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <mutex>
#include <shared_mutex>
#include <utility>

#include "moengine/core/check.h"
#include "moengine/core/json.h"

namespace moengine {
namespace {

constexpr std::string_view kAssetsDirectory = "assets/";
constexpr std::string_view kCacheDirectory = ".moengine/cache/";
constexpr std::string_view kMetaExtension = ".meta";
// Of the cache itself. Another version is ignored and written anew.
constexpr int kRecordVersion = 1;

std::string LowerCaseName(std::string_view path) {
  std::string name(path.substr(path.rfind('/') + 1));
  std::ranges::transform(name, name.begin(), [](char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
  });
  return name;
}

// Temporary files, and those of version control and the operating system.
bool IsHidden(std::string_view path) {
  return path.starts_with('.') || path.find("/.") != std::string_view::npos;
}

std::optional<ContentHash> ParseHash(const Json& json) {
  if (!json.is_string()) return std::nullopt;
  const std::string& text = json.get_ref<const std::string&>();
  ContentHash hash;
  if (text.size() != 2 * hash.bytes.size()) return std::nullopt;
  for (size_t i = 0; i < text.size(); ++i) {
    const size_t digit = std::string_view("0123456789abcdef").find(text[i]);
    if (digit == std::string_view::npos) return std::nullopt;
    hash.bytes[i / 2] =
        static_cast<uint8_t>(size_t{hash.bytes[i / 2]} * 16 + digit);
  }
  return hash;
}

}  // namespace

std::string AssetPipeline::RecordPath(const AssetId& id) {
  return std::format("{}records/{}.json", kCacheDirectory, id.ToString());
}

// Named by content, so that an interrupted import cannot leave a record that
// belongs to other results.
std::string AssetPipeline::ObjectPath(const ContentHash& content) {
  return std::format("{}objects/{}", kCacheDirectory, content.ToString());
}

void AssetPipeline::AddImporter(std::unique_ptr<Importer> importer) {
  MO_CHECK(importer, "there is no importer");
  for (const auto& other : importers_) {
    MO_CHECK(other->name() != importer->name(), "repeated importer name");
    const std::vector<std::string> taken = other->extensions();
    for (const std::string& extension : importer->extensions()) {
      MO_CHECK(std::ranges::find(taken, extension) == taken.end(),
               "two importers for " + extension);
    }
  }
  importers_.push_back(std::move(importer));
}

const Importer* AssetPipeline::FindImporter(std::string_view path) const {
  const std::string name = LowerCaseName(path);
  const Importer* found = nullptr;
  size_t longest = 0;
  for (const auto& importer : importers_) {
    for (const std::string& extension : importer->extensions()) {
      if (name.ends_with(extension) && extension.size() > longest) {
        found = importer.get();
        longest = extension.size();
      }
    }
  }
  return found;
}

StatusOr<RefreshReport> AssetPipeline::Refresh() {
  MO_ASSIGN_OR_RETURN(Prepared prepared, PrepareRefresh());
  return ApplyRefresh(std::move(prepared));
}

StatusOr<AssetPipeline::Prepared> AssetPipeline::PrepareRefresh() {
  Prepared prepared;
  RefreshReport& report = prepared.report_;
  std::vector<std::string> paths;
  MO_ASSIGN_OR_RETURN(const bool exists, files_.Exists(kAssetsDirectory));
  if (exists) {
    MO_ASSIGN_OR_RETURN(paths, files_.ListFiles(kAssetsDirectory));
  }
  std::erase_if(paths, IsHidden);
  const std::set<std::string> all_files(paths.begin(), paths.end());

  std::map<AssetId, Source>& sources = prepared.sources_;
  const auto add_problem = [&](const std::string& path, bool is_error,
                               std::string message) {
    report.problems.push_back({path, is_error, std::move(message)});
  };
  for (const std::string& path : paths) {
    if (path.ends_with(kMetaExtension)) {
      const std::string source =
          path.substr(0, path.size() - kMetaExtension.size());
      if (!all_files.contains(source)) {
        add_problem(source, false,
                    "is missing, but its .meta file is still there");
      }
      continue;
    }
    const Importer* importer = FindImporter(path);
    if (importer == nullptr) continue;
    StatusOr<AssetMeta> meta =
        ReadOrCreateMeta(path, all_files, sources, report);
    if (!meta.ok()) {
      prepared.all_known_ = false;
      add_problem(path, true,
                  meta.status().WithContext("its .meta file").ToString());
      continue;
    }
    const AssetId id = meta->id;
    sources[id] = {.path = path,
                   .meta = *std::move(meta),
                   .importer = importer,
                   .record = {}};
  }

  std::map<AssetId, Asset>& assets = prepared.assets_;
  for (auto& [id, source] : sources) {
    bool has_record = false;
    const Status status = Update(id, source, has_record, report);
    if (!status.ok()) add_problem(source.path, true, status.ToString());
    if (!has_record) continue;
    for (const std::string& warning : source.record.warnings) {
      add_problem(source.path, false, warning);
    }
    const std::string path = source.path.substr(kAssetsDirectory.size());
    for (const Output& output : source.record.outputs) {
      const AssetId asset_id = ImportedAssetId(id, output.key);
      assets[asset_id] = {
          .info = {.id = asset_id,
                   .type = output.type,
                   .path = output.key.empty() ? path : path + "#" + output.key},
          .content = output.content,
          .source = id};
    }
  }

  for (const auto& [id, asset] : assets) {
    const auto old = assets_.find(id);
    if (old == assets_.end() || old->second.content != asset.content ||
        old->second.info.type != asset.info.type) {
      report.changed.push_back(id);
    }
  }
  for (const auto& [id, asset] : assets_) {
    if (!assets.contains(id)) report.changed.push_back(id);
  }
  std::ranges::sort(report.changed);
  std::ranges::sort(report.imported);
  std::ranges::stable_sort(report.problems, {}, &AssetProblem::path);

  return prepared;
}

RefreshReport AssetPipeline::ApplyRefresh(Prepared prepared) {
  // Until the old files are gone too, or Load could look for one of them.
  const std::unique_lock lock(mutex_);
  sources_ = std::move(prepared.sources_);
  assets_ = std::move(prepared.assets_);
  if (prepared.all_known_) RemoveUnusedCacheFiles();
  return std::move(prepared.report_);
}

Status AssetPipeline::Update(const AssetId& id, Source& source,
                             bool& has_record, RefreshReport& report) {
  std::optional<Record> record = ReadRecord(id);
  has_record = record.has_value();
  if (record) source.record = *std::move(record);
  if (has_record) {
    if (const std::optional<ContentHash> hash = HashOf(source.path)) {
      MO_ASSIGN_OR_RETURN(const ContentHash input, InputHash(source, *hash));
      if (IsUpToDate(source.record, input)) return OkStatus();
    }
  }
  MO_ASSIGN_OR_RETURN(const std::string content, files_.ReadFile(source.path));
  // Not the hash from above, because the file may have changed since then.
  MO_ASSIGN_OR_RETURN(const ContentHash input,
                      InputHash(source, HashContent(content)));
  MO_ASSIGN_OR_RETURN(source.record,
                      Import(source, content, input, source.tried_files));
  has_record = true;
  report.imported.push_back(source.path);
  return OkStatus();
}

std::optional<ContentHash> AssetPipeline::HashOf(const std::string& path) {
  const StatusOr<FileStamp> stamp = files_.Stamp(path);
  if (!stamp.ok()) {
    known_hashes_.erase(path);
    return std::nullopt;
  }
  const auto known = known_hashes_.find(path);
  if (known != known_hashes_.end() && known->second.stamp == *stamp) {
    return known->second.hash;
  }
  known_hashes_.erase(path);
  const auto now = std::filesystem::file_time_type::clock::now();
  const StatusOr<std::string> content = files_.ReadFile(path);
  if (!content.ok()) return std::nullopt;
  const ContentHash hash = HashContent(*content);
  // Another change to a file that has just been written may give the same
  // stamp, so it cannot be relied on yet.
  constexpr std::chrono::seconds kClockResolution(2);
  if (stamp->modified + kClockResolution < now) {
    known_hashes_[path] = {.stamp = *stamp, .hash = hash};
  }
  return hash;
}

StatusOr<AssetMeta> AssetPipeline::ReadOrCreateMeta(
    const std::string& path, const std::set<std::string>& all_files,
    std::map<AssetId, Source>& sources, RefreshReport& report) const {
  const std::string meta_path = path + std::string(kMetaExtension);
  AssetMeta meta;
  if (all_files.contains(meta_path)) {
    MO_ASSIGN_OR_RETURN(const std::string text, files_.ReadFile(meta_path));
    MO_ASSIGN_OR_RETURN(meta, ParseAssetMeta(text));
    const auto other = sources.find(meta.id);
    if (other == sources.end()) return meta;

    // Somebody copied a file together with its .meta file. The one that had the
    // ID before keeps it, because references mean that one.
    const auto known = sources_.find(meta.id);
    const bool keep = known != sources_.end() && known->second.path == path;
    const std::string changed_path = keep ? other->second.path : path;
    AssetMeta changed_meta = keep ? other->second.meta : meta;
    const AssetId new_id = AssetId::Random();
    changed_meta.id = new_id;
    MO_ASSIGN_OR_RETURN(const std::string text_with_new_id,
                        WriteAssetMeta(changed_meta));
    MO_RETURN_IF_ERROR(files_.WriteFile(
        changed_path + std::string(kMetaExtension), text_with_new_id));
    report.problems.push_back(
        {changed_path, false,
         std::format("had the same ID as \"{}\" and was given a new one",
                     keep ? path : other->second.path)});
    if (!keep) return changed_meta;
    Source moved = std::move(other->second);
    sources.erase(other);
    moved.meta = std::move(changed_meta);
    sources[new_id] = std::move(moved);
    return meta;
  }
  meta.id = AssetId::Random();
  MO_ASSIGN_OR_RETURN(const std::string text, WriteAssetMeta(meta));
  MO_RETURN_IF_ERROR(files_.WriteFile(meta_path, text));
  return meta;
}

StatusOr<ContentHash> AssetPipeline::InputHash(const Source& source,
                                               const ContentHash& content) {
  MO_ASSIGN_OR_RETURN(const std::string settings,
                      WriteJson(source.meta.settings, JsonStyle::kCompact));
  // The path is not included, so that moving a file needs no new import. If
  // that changes what it refers to, the dependencies show it.
  return ContentHasher()
      .Add(source.importer->name())
      .Add(uint64_t{source.importer->version()})
      .Add(settings)
      .Add(content.ToString())
      .Finish();
}

bool AssetPipeline::HasAllObjects(const Record& record) const {
  return std::ranges::all_of(record.outputs, [&](const Output& output) {
    const StatusOr<bool> exists = files_.Exists(ObjectPath(output.content));
    return exists.ok() && *exists;
  });
}

bool AssetPipeline::IsUpToDate(const Record& record, const ContentHash& input) {
  if (record.input != input || !HasAllObjects(record)) return false;
  return std::ranges::all_of(record.dependencies, [&](const auto& dependency) {
    return HashOf(dependency.first) == dependency.second;
  });
}

StatusOr<AssetPipeline::Record> AssetPipeline::Import(
    const Source& source, std::string_view content, const ContentHash& input,
    std::vector<std::string>& tried_files) const {
  ImportContext context(files_, source.meta.id, source.path, content,
                        source.meta.settings);
  StatusOr<ImportResult> imported = source.importer->Import(context);
  for (const auto& [path, hash] : context.dependencies()) {
    tried_files.push_back(path);
  }
  MO_ASSIGN_OR_RETURN(ImportResult result, std::move(imported));
  Record record{.input = input,
                .dependencies = context.dependencies(),
                .outputs = {},
                .warnings = std::move(result.warnings)};
  std::set<std::string> keys;
  for (const ImportedAsset& asset : result.assets) {
    if (!keys.insert(asset.key).second) {
      return Status(StatusCode::kInternal,
                    std::format("importer \"{}\" repeats the key \"{}\"",
                                source.importer->name(), asset.key));
    }
    const ContentHash hash = HashContent(asset.file);
    MO_RETURN_IF_ERROR(files_.WriteFile(ObjectPath(hash), asset.file));
    record.outputs.push_back(
        {.key = asset.key, .type = asset.type, .content = hash});
  }
  // Last, so that a record never refers to files that are not there yet.
  MO_RETURN_IF_ERROR(WriteRecord(source.meta.id, record));
  return record;
}

Status AssetPipeline::WriteRecord(const AssetId& id,
                                  const Record& record) const {
  Json dependencies = Json::object();
  for (const auto& [path, hash] : record.dependencies) {
    dependencies[path] = hash ? Json(hash->ToString()) : Json(nullptr);
  }
  Json outputs = Json::array();
  for (const Output& output : record.outputs) {
    outputs.push_back({{"key", output.key},
                       {"type", static_cast<uint32_t>(output.type)},
                       {"content", output.content.ToString()}});
  }
  const Json json = {{"version", kRecordVersion},
                     {"input", record.input.ToString()},
                     {"dependencies", std::move(dependencies)},
                     {"outputs", std::move(outputs)},
                     {"warnings", record.warnings}};
  MO_ASSIGN_OR_RETURN(const std::string text,
                      WriteJson(json, JsonStyle::kPretty));
  return files_.WriteFile(RecordPath(id), text);
}

std::optional<AssetPipeline::Record> AssetPipeline::ReadRecord(
    const AssetId& id) const {
  const StatusOr<std::string> text = files_.ReadFile(RecordPath(id));
  if (!text.ok()) return std::nullopt;
  const StatusOr<Json> parsed = ParseJson(*text);
  if (!parsed.ok() || !parsed->is_object()) return std::nullopt;
  const Json& json = *parsed;
  for (const std::string_view key :
       {"version", "input", "dependencies", "outputs", "warnings"}) {
    if (!json.contains(key)) return std::nullopt;
  }
  const std::optional<ContentHash> input = ParseHash(json["input"]);
  if (json["version"] != kRecordVersion || !input ||
      !json["dependencies"].is_object() || !json["outputs"].is_array() ||
      !json["warnings"].is_array()) {
    return std::nullopt;
  }
  Record record{
      .input = *input, .dependencies = {}, .outputs = {}, .warnings = {}};
  for (const auto& [path, value] : json["dependencies"].items()) {
    const std::optional<ContentHash> hash = ParseHash(value);
    if (!hash && !value.is_null()) return std::nullopt;
    record.dependencies[path] = hash;
  }
  for (const Json& output : json["outputs"]) {
    if (!output.is_object() || !output.contains("key") ||
        !output["key"].is_string() || !output.contains("type") ||
        !output["type"].is_number_unsigned() || !output.contains("content")) {
      return std::nullopt;
    }
    const std::optional<ContentHash> content = ParseHash(output["content"]);
    if (!content) return std::nullopt;
    record.outputs.push_back(
        {.key = output["key"].get_ref<const std::string&>(),
         .type = static_cast<AssetType>(output["type"].get<uint32_t>()),
         .content = *content});
  }
  for (const Json& warning : json["warnings"]) {
    if (!warning.is_string()) return std::nullopt;
    record.warnings.push_back(warning.get_ref<const std::string&>());
  }
  return record;
}

void AssetPipeline::RemoveUnusedCacheFiles() const {
  std::set<std::string> used;
  for (const auto& [id, source] : sources_) {
    used.insert(RecordPath(id));
    for (const Output& output : source.record.outputs) {
      used.insert(ObjectPath(output.content));
    }
  }
  // Failures do not matter: the files only take up space until the next time.
  const StatusOr<bool> exists = files_.Exists(kCacheDirectory);
  if (!exists.ok() || !*exists) return;
  const StatusOr<std::vector<std::string>> paths =
      files_.ListFiles(kCacheDirectory);
  if (!paths.ok()) return;
  for (const std::string& path : *paths) {
    if (!used.contains(path)) static_cast<void>(files_.RemoveFile(path));
  }
}

const AssetInfo* AssetPipeline::Find(const AssetId& id) const {
  const auto found = assets_.find(id);
  return found == assets_.end() ? nullptr : &found->second.info;
}

std::vector<const AssetInfo*> AssetPipeline::List() const {
  std::vector<const AssetInfo*> result;
  result.reserve(assets_.size());
  for (const auto& [id, asset] : assets_) result.push_back(&asset.info);
  std::ranges::sort(result, {}, &AssetInfo::path);
  return result;
}

std::optional<AssetSource> AssetPipeline::FindSource(const AssetId& id) const {
  const auto asset = assets_.find(id);
  const auto found =
      sources_.find(asset == assets_.end() ? id : asset->second.source);
  if (found == sources_.end()) return std::nullopt;
  const Source& source = found->second;
  return AssetSource{.id = found->first,
                     .path = source.path,
                     .settings = source.meta.settings,
                     .settings_type = source.importer->settings_type()};
}

std::optional<AssetSource> AssetPipeline::FindSource(
    std::string_view path) const {
  for (const auto& [id, source] : sources_) {
    if (source.path == path) return FindSource(id);
  }
  return std::nullopt;
}

std::vector<std::string> AssetPipeline::UsersOf(std::string_view path) const {
  std::vector<std::string> users;
  for (const auto& [id, source] : sources_) {
    if (source.record.dependencies.contains(std::string(path))) {
      users.push_back(source.path);
    }
  }
  std::ranges::sort(users);
  return users;
}

std::vector<std::string> AssetPipeline::OutsideFiles() const {
  std::set<std::string> paths;
  for (const auto& [id, source] : sources_) {
    for (const auto& [path, hash] : source.record.dependencies) {
      paths.insert(path);
    }
    paths.insert(source.tried_files.begin(), source.tried_files.end());
  }
  std::erase_if(paths, [](const std::string& path) {
    return path.starts_with(kAssetsDirectory);
  });
  return {paths.begin(), paths.end()};
}

StatusOr<std::string> AssetPipeline::Load(const AssetId& id) const {
  const std::shared_lock lock(mutex_);
  const auto found = assets_.find(id);
  if (found == assets_.end()) {
    return Status(StatusCode::kNotFound,
                  std::format("there is no asset {}", id.ToString()));
  }
  const Asset& asset = found->second;
  const std::string object = ObjectPath(asset.content);
  StatusOr<std::string> file = files_.ReadFile(object);
  if (file.ok() && HashContent(*file) == asset.content) return file;

  const Source& source = sources_.at(asset.source);
  const auto import_again = [&]() -> StatusOr<std::string> {
    MO_ASSIGN_OR_RETURN(const std::string content,
                        files_.ReadFile(source.path));
    MO_ASSIGN_OR_RETURN(const ContentHash input,
                        InputHash(source, HashContent(content)));
    // Otherwise the result would be another one than Refresh has reported.
    if (input != source.record.input) {
      return Status(StatusCode::kFailedPrecondition,
                    "the source has changed; refresh first");
    }
    std::vector<std::string> ignored;
    MO_RETURN_IF_ERROR(Import(source, content, input, ignored).status());
    MO_ASSIGN_OR_RETURN(std::string result, files_.ReadFile(object));
    if (HashContent(result) != asset.content) {
      return Status(StatusCode::kDataLoss, "the cached file is damaged");
    }
    return result;
  };
  StatusOr<std::string> result = import_again();
  if (result.ok()) return result;
  return result.status().WithContext(asset.info.path);
}

}  // namespace moengine
