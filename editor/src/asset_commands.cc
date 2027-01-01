#include "moengine/editor/asset_commands.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "asset_files.h"
#include "moengine/assets/cooked_file.h"
#include "moengine/assets/material.h"
#include "moengine/core/file_system.h"
#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/editor/asset_meta.h"
#include "moengine/editor/editor_session.h"
#include "moengine/editor/made_files.h"
#include "moengine/editor/shape.h"
#include "moengine/editor/sound.h"
#include "moengine/reflect/fields.h"
#include "moengine/reflect/json_schema.h"
#include "moengine/scene/scene_file.h"
#include "poly_haven.h"

namespace moengine {
namespace {

constexpr std::string_view kTrash = ".moengine/trash/";

struct AssetListRequest {
  std::optional<AssetType> type;
  std::string path;
  int offset = 0;
  int limit = 200;
};
struct AssetEntry {
  AssetRef asset;
  AssetType type = AssetType::kMesh;
};
struct AssetIssue {
  std::string file;
  bool is_error = false;
  std::string message;
};
struct AssetList {
  std::vector<AssetEntry> assets;
  int total = 0;
  std::optional<int> next_offset;
  std::vector<AssetIssue> problems;
};
struct AssetRequest {
  std::string asset;
};
struct AssetDetails {
  AssetRef asset;
  std::optional<AssetType> type;
  std::string file;
  std::vector<AssetEntry> same_file;
  Json settings = Json::object();
  Json settings_schema = Json::object();
  Json fields = Json::object();
  std::vector<std::string> used_by;
  std::vector<AssetIssue> problems;
};
enum class Resolution { k1k, k2k, k4k, k8k };
constexpr std::array kResolutionNames = {"1k", "2k", "4k", "8k"};

struct AssetImportRequest {
  std::string from;
  std::string path;
  Json settings = Json::object();
  bool overwrite = false;
};
struct FetchRequest {
  std::string name;
  Resolution resolution = Resolution::k2k;
  std::string path;
  bool overwrite = false;
};
struct AssetFileResult {
  std::string file;
  std::vector<AssetEntry> assets;
  std::vector<AssetIssue> problems;
};
struct AssetSettingsRequest {
  std::string asset;
  Json settings = Json::object();
};
struct AssetMoveRequest {
  std::string asset;
  std::string path;
};
struct AssetDeleteRequest {
  std::string asset;
  bool force = false;
};
struct AssetDeleted {
  std::string trash_id;
  std::vector<std::string> used_by;
};
struct AssetRestoreRequest {
  std::string trash_id;
};
template <typename T>
struct MadeFileRequest {
  std::string path;
  T value;
  bool overwrite = false;
};
struct MadeFileSetRequest {
  std::string asset;
  Json fields = Json::object();
};

Status Invalid(std::string message) {
  return Status(StatusCode::kInvalidArgument, std::move(message));
}

// ---- Reading ---------------------------------------------------------------

AssetEntry EntryOf(const AssetInfo& asset) {
  return {.asset = {.id = asset.id, .path = asset.path}, .type = asset.type};
}

// Everything that was made from a file in the project.
std::vector<AssetEntry> AssetsFrom(const Project& project,
                                   std::string_view file) {
  const std::string path(file.substr(kAssetsDirectory.size()));
  std::vector<AssetEntry> result;
  for (const AssetInfo* const asset : project.assets().List()) {
    if (asset->path == path || asset->path.starts_with(path + "#")) {
      result.push_back(EntryOf(*asset));
    }
  }
  return result;
}

// All of the last refresh, or only those of a file.
std::vector<AssetIssue> IssuesOf(const Project& project,
                                 std::string_view file = "") {
  std::vector<AssetIssue> result;
  for (const AssetProblem& problem : project.problems()) {
    if (!file.empty() && problem.path != file) continue;
    result.push_back({.file = problem.path,
                      .is_error = problem.is_error,
                      .message = problem.message});
  }
  return result;
}

AssetFileResult ResultOf(const Project& project, const std::string& file) {
  return {.file = file,
          .assets = AssetsFrom(project, file),
          .problems = IssuesOf(project, file)};
}

StatusOr<AssetSource> FindSourceOf(const Project& project,
                                   std::string_view asset) {
  // A file whose first import failed has no assets, but a path.
  if (const StatusOr<std::string> path = AssetFilePath(asset); path.ok()) {
    if (auto source = project.assets().FindSource(std::string_view(*path))) {
      return *std::move(source);
    }
  }
  MO_ASSIGN_OR_RETURN(const AssetRef found, FindAsset(project, asset));
  std::optional<AssetSource> source = project.assets().FindSource(found.id);
  if (source) return *std::move(source);
  return Status(StatusCode::kInternal, "the asset has no file");
}

StatusOr<AssetList> ListAssets(const Project& project, EditorSession& session,
                               const AssetListRequest& request) {
  MO_RETURN_IF_ERROR(session.RefreshAssets());
  AssetList result{.problems = IssuesOf(project)};
  for (const AssetInfo* const asset : project.assets().List()) {
    if (request.type && *request.type != asset->type) continue;
    if (asset->path.find(request.path) == std::string::npos) continue;
    if (result.total >= request.offset &&
        result.assets.size() < static_cast<size_t>(request.limit)) {
      result.assets.push_back(EntryOf(*asset));
    }
    ++result.total;
  }
  const int end = request.offset + static_cast<int>(result.assets.size());
  if (!result.assets.empty() && end < result.total) result.next_offset = end;
  return result;
}

// Files, and possibly the open scene, that refer to anything from this source.
StatusOr<std::vector<std::string>> UsersOf(const Project& project,
                                           const EditorSession& session,
                                           const AssetSource& source) {
  std::vector<std::string> ids = {source.id.ToString()};
  for (const AssetEntry& asset : AssetsFrom(project, source.path)) {
    ids.push_back(asset.asset.id.ToString());
  }
  const auto refers = [&](const std::string& text) {
    return std::ranges::any_of(ids, [&](const std::string& id) {
      return text.find(id) != std::string::npos;
    });
  };
  std::vector<std::string> users = project.assets().UsersOf(source.path);
  MO_ASSIGN_OR_RETURN(const std::vector<std::string> files,
                      project.files().ListFiles(""));
  for (const std::string& file : files) {
    if (!file.ends_with(".json") || file.starts_with('.') ||
        file.find("/.") != std::string::npos || file == source.path ||
        std::ranges::find(users, file) != users.end()) {
      continue;
    }
    MO_ASSIGN_OR_RETURN(const std::string text, project.files().ReadFile(file));
    if (refers(text)) users.push_back(file);
  }
  std::ranges::sort(users);
  if (std::ranges::find(users, session.scene_path()) == users.end()) {
    MO_ASSIGN_OR_RETURN(const std::string text, WriteScene(session.scene()));
    if (refers(text)) users.emplace_back("the open scene, which is not saved");
  }
  return users;
}

StatusOr<AssetDetails> GetAsset(const Project& project, EditorSession& session,
                                const AssetRequest& request) {
  MO_RETURN_IF_ERROR(session.RefreshAssets());
  MO_ASSIGN_OR_RETURN(const AssetSource source,
                      FindSourceOf(project, request.asset));
  AssetDetails result{.file = source.path,
                      .same_file = AssetsFrom(project, source.path),
                      .settings = source.settings,
                      .problems = IssuesOf(project, source.path)};
  if (const StatusOr<AssetRef> asset = FindAsset(project, request.asset);
      asset.ok()) {
    result.asset = *asset;
    result.type = project.assets().Find(asset->id)->type;
  }
  std::erase_if(result.same_file, [&](const AssetEntry& asset) {
    return asset.asset == result.asset;
  });
  if (source.settings_type) {
    result.settings_schema = JsonSchema(*source.settings_type);
  }
  if (FindMadeFileKind(source.path)) {
    MO_ASSIGN_OR_RETURN(const std::string text,
                        project.files().ReadFile(source.path));
    if (StatusOr<Json> fields = ParseJson(text);
        fields.ok() && fields->is_object()) {
      result.fields = *std::move(fields);
    }
  }
  MO_ASSIGN_OR_RETURN(result.used_by, UsersOf(project, session, source));
  return result;
}

// ---- Importing -------------------------------------------------------------

struct NewFile {
  std::string path;  // In the project.
  std::string content;
};

// "%20" and the like, as in the addresses in glTF files.
std::string DecodePercent(std::string_view text) {
  constexpr std::string_view kDigits = "0123456789abcdef";
  const auto digit = [&](char c) {
    return kDigits.find(c >= 'A' && c <= 'F' ? static_cast<char>(c + 32) : c);
  };
  std::string result;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size()) {
      const size_t high = digit(text[i + 1]);
      const size_t low = digit(text[i + 2]);
      if (high != std::string_view::npos && low != std::string_view::npos) {
        result += static_cast<char>(high * 16 + low);
        i += 2;
        continue;
      }
    }
    result += text[i];
  }
  return result;
}

// The buffers and images that a .gltf file has next to it or in directories
// below. Others are left out, and importing the file says that they are
// missing.
std::vector<std::string> CompanionsOf(const std::string& gltf) {
  std::vector<std::string> result;
  const StatusOr<Json> json = ParseJson(gltf);
  if (!json.ok() || !json->is_object()) return result;
  for (const char* const list : {"buffers", "images"}) {
    if (!json->contains(list) || !(*json)[list].is_array()) continue;
    for (const Json& item : (*json)[list]) {
      if (!item.is_object() || !item.contains("uri") ||
          !item["uri"].is_string()) {
        continue;
      }
      const std::string& uri = item["uri"].get_ref<const std::string&>();
      if (uri.starts_with("data:")) continue;
      const StatusOr<std::string> path =
          NormalizeVirtualPath(DecodePercent(uri));
      if (!path.ok()) continue;
      // Nothing else, so that a file from somewhere cannot ask for secrets.
      const bool is_expected = std::ranges::any_of(
          std::vector<std::string_view>{".bin", ".png", ".jpg", ".jpeg"},
          [&](std::string_view ending) { return path->ends_with(ending); });
      if (is_expected) result.push_back(*path);
    }
  }
  return result;
}

StatusOr<std::vector<NewFile>> ReadOutsideFiles(const std::string& from,
                                                const std::string& to) {
  const std::filesystem::path path = PathFromUtf8(from);
  if (!path.is_absolute()) {
    return Invalid("`from` must be an absolute path");
  }
  MO_ASSIGN_OR_RETURN(const FileSystem outside,
                      FileSystem::Open(path.parent_path()));
  std::vector<NewFile> files(1);
  files[0].path = to;
  MO_ASSIGN_OR_RETURN(files[0].content,
                      outside.ReadFile(Utf8FromPath(path.filename())));
  if (!to.ends_with(".gltf")) return files;
  const std::string directory = to.substr(0, to.rfind('/') + 1);
  for (const std::string& companion : CompanionsOf(files[0].content)) {
    StatusOr<std::string> content = outside.ReadFile(companion);
    if (!content.ok()) return content.status().WithContext(companion);
    files.push_back(
        {.path = directory + companion, .content = *std::move(content)});
  }
  return files;
}

StatusOr<std::string> MetaText(const AssetId& id, Json settings) {
  return WriteAssetMeta({.id = id, .settings = std::move(settings)});
}

StatusOr<AssetFileResult> ImportAsset(const Project& project,
                                      EditorSession& session,
                                      const AssetImportRequest& request) {
  MO_ASSIGN_OR_RETURN(const std::string path, AssetFilePath(request.path));
  if (!project.assets().CanImport(path)) {
    return Invalid("\"" + path + "\": files of this kind cannot be imported");
  }
  MO_ASSIGN_OR_RETURN(const std::vector<NewFile> files,
                      ReadOutsideFiles(request.from, path));
  for (const NewFile& file : files) {
    MO_ASSIGN_OR_RETURN(const bool exists, project.files().Exists(file.path));
    if (!exists || request.overwrite) continue;
    MO_ASSIGN_OR_RETURN(const std::string content,
                        project.files().ReadFile(file.path));
    // Models often share textures.
    if (file.path != path && content == file.content) continue;
    return Status(StatusCode::kAlreadyExists,
                  "\"" + file.path + "\" already exists; set overwrite");
  }
  const Status status = ChangeAssetFiles(
      session, project, [&](AssetFileChange& change) -> Status {
        for (const NewFile& file : files) {
          MO_RETURN_IF_ERROR(change.Write(file.path, file.content));
        }
        if (request.settings.empty()) return OkStatus();
        const std::optional<AssetSource> old =
            project.assets().FindSource(std::string_view(path));
        MO_ASSIGN_OR_RETURN(
            const std::string meta,
            MetaText(old ? old->id : AssetId::Random(), request.settings));
        return change.Write(path + std::string(kMetaEnding), meta);
      });
  MO_RETURN_IF_ERROR(status);
  return ResultOf(project, path);
}

StatusOr<AssetFileResult> SetImportSettings(
    const Project& project, EditorSession& session,
    const AssetSettingsRequest& request) {
  std::string path;
  const Status status = ChangeAssetFiles(
      session, project, [&](AssetFileChange& change) -> Status {
        MO_ASSIGN_OR_RETURN(AssetSource source,
                            FindSourceOf(project, request.asset));
        path = source.path;
        for (const auto& [name, value] : request.settings.items()) {
          if (value.is_null()) {
            source.settings.erase(name);
          } else {
            source.settings[name] = value;
          }
        }
        MO_ASSIGN_OR_RETURN(const std::string meta,
                            MetaText(source.id, std::move(source.settings)));
        return change.Write(path + std::string(kMetaEnding), meta);
      });
  MO_RETURN_IF_ERROR(status);
  return ResultOf(project, path);
}

// ---- Moving and deleting ---------------------------------------------------

StatusOr<AssetFileResult> MoveAsset(const Project& project,
                                    EditorSession& session,
                                    const AssetMoveRequest& request) {
  MO_ASSIGN_OR_RETURN(const std::string to, AssetFilePath(request.path));
  if (!project.assets().CanImport(to)) {
    return Invalid("\"" + to + "\": the ending must stay the same");
  }
  MO_ASSIGN_OR_RETURN(const bool exists, project.files().Exists(to));
  if (exists) {
    return Status(StatusCode::kAlreadyExists, "\"" + to + "\" already exists");
  }
  const Status status = ChangeAssetFiles(
      session, project, [&](AssetFileChange& change) -> Status {
        MO_ASSIGN_OR_RETURN(const AssetSource source,
                            FindSourceOf(project, request.asset));
        for (const std::string_view ending :
             {std::string_view(), kMetaEnding}) {
          const std::string old = source.path + std::string(ending);
          MO_ASSIGN_OR_RETURN(const std::string content,
                              project.files().ReadFile(old));
          MO_RETURN_IF_ERROR(change.Write(to + std::string(ending), content));
          MO_RETURN_IF_ERROR(change.Remove(old));
        }
        return OkStatus();
      });
  MO_RETURN_IF_ERROR(status);
  return ResultOf(project, to);
}

std::string TrashDirectory(const AssetId& id) {
  return std::string(kTrash) + id.ToString() + "/";
}

StatusOr<AssetDeleted> DeleteAsset(const Project& project,
                                   EditorSession& session,
                                   const AssetDeleteRequest& request) {
  MO_ASSIGN_OR_RETURN(AssetFileChange change,
                      AssetFileChange::Begin(session, project));
  MO_ASSIGN_OR_RETURN(const AssetSource source,
                      FindSourceOf(project, request.asset));
  AssetDeleted result{.trash_id = source.id.ToString()};
  MO_ASSIGN_OR_RETURN(result.used_by, UsersOf(project, session, source));
  if (!result.used_by.empty() && !request.force) {
    std::string users;
    for (const std::string& user : result.used_by) {
      users += (users.empty() ? "" : ", ") + user;
    }
    return Status(StatusCode::kFailedPrecondition,
                  "the asset is still used by " + users +
                      "; change these first, or set force");
  }
  const auto remove = [&]() -> Status {
    for (const std::string_view ending : {std::string_view(), kMetaEnding}) {
      const std::string path = source.path + std::string(ending);
      MO_ASSIGN_OR_RETURN(const std::string content,
                          project.files().ReadFile(path));
      MO_RETURN_IF_ERROR(
          project.files().WriteFile(TrashDirectory(source.id) + path, content));
      MO_RETURN_IF_ERROR(change.Remove(path));
    }
    return session.RefreshAssets();
  };
  const Status status = remove();
  if (!status.ok()) {
    change.Revert();
    return status;
  }
  return result;
}

StatusOr<AssetFileResult> RestoreAsset(const Project& project,
                                       EditorSession& session,
                                       const AssetRestoreRequest& request) {
  MO_ASSIGN_OR_RETURN(const AssetId id, AssetId::Parse(request.trash_id));
  const std::string trash = TrashDirectory(id);
  const FileSystem& files = project.files();
  MO_ASSIGN_OR_RETURN(const bool exists, files.Exists(trash));
  std::vector<std::string> paths;
  if (exists) {
    MO_ASSIGN_OR_RETURN(paths, files.ListFiles(trash));
  }
  if (paths.empty()) {
    return Status(StatusCode::kNotFound, "there is no such asset in the trash");
  }
  std::string restored;
  const Status status = ChangeAssetFiles(
      session, project, [&](AssetFileChange& change) -> Status {
        for (const std::string& path : paths) {
          const std::string to = path.substr(trash.size());
          MO_ASSIGN_OR_RETURN(const bool is_taken, files.Exists(to));
          if (is_taken) {
            return Status(StatusCode::kAlreadyExists,
                          "\"" + to + "\" already exists");
          }
          MO_ASSIGN_OR_RETURN(const std::string content, files.ReadFile(path));
          MO_RETURN_IF_ERROR(change.Write(to, content));
          if (!to.ends_with(kMetaEnding)) restored = to;
        }
        return OkStatus();
      });
  MO_RETURN_IF_ERROR(status);
  for (const std::string& path : paths) {
    MO_RETURN_IF_ERROR(files.RemoveFile(path));
  }
  return ResultOf(project, restored);
}

// ---- Made in the editor ----------------------------------------------------

template <typename T>
StatusOr<std::string> MadeFileText(const TypeRegistry& types, const T& value) {
  MO_ASSIGN_OR_RETURN(const Json fields, GetFields(*types.Find<T>(), &value,
                                                   FieldSelection::kChanged));
  return WriteJson(fields, JsonStyle::kPretty);
}

// A mistake that the type does not exclude shows when the file is imported.
// Then ChangeAssetFiles fails, and has taken the change back.
template <typename T>
StatusOr<AssetFileResult> CreateMadeFile(const Project& project,
                                         const TypeRegistry& types,
                                         EditorSession& session,
                                         const MadeFileKind& kind,
                                         const MadeFileRequest<T>& request) {
  MO_ASSIGN_OR_RETURN(const std::string path, AssetFilePath(request.path));
  if (!path.ends_with(kind.ending)) {
    return Invalid(
        std::format("the path of a {} ends with {}", kind.noun, kind.ending));
  }
  MO_ASSIGN_OR_RETURN(const bool exists, project.files().Exists(path));
  if (exists && !request.overwrite) {
    return Status(StatusCode::kAlreadyExists,
                  std::format("\"{}\" already exists; use {}, or set overwrite",
                              path, kind.set));
  }
  MO_ASSIGN_OR_RETURN(const std::string text,
                      MadeFileText(types, request.value));
  const Status status = ChangeAssetFiles(
      session, project,
      [&](AssetFileChange& change) { return change.Write(path, text); });
  MO_RETURN_IF_ERROR(status);
  return ResultOf(project, path);
}

template <typename T>
StatusOr<AssetFileResult> SetMadeFile(const Project& project,
                                      const TypeRegistry& types,
                                      EditorSession& session,
                                      const MadeFileKind& kind,
                                      const MadeFileSetRequest& request) {
  std::string path;
  const Status status = ChangeAssetFiles(
      session, project, [&](AssetFileChange& change) -> Status {
        MO_ASSIGN_OR_RETURN(const AssetSource source,
                            FindSourceOf(project, request.asset));
        path = source.path;
        if (!path.ends_with(kind.ending)) {
          return Invalid(std::format(
              "\"{}\" is not a {} of its own; create one with {} to replace it",
              request.asset, kind.noun, kind.create));
        }
        MO_ASSIGN_OR_RETURN(const std::string old,
                            project.files().ReadFile(path));
        MO_ASSIGN_OR_RETURN(const Json old_fields, ParseJson(old));
        T value;
        const StructInfo& type = *types.Find<T>();
        MO_RETURN_IF_ERROR(SetFields(type, old_fields, &value));
        Json fields = request.fields;
        MO_RETURN_IF_ERROR(CompleteAssetRefs(
            type,
            [&](std::string_view name) { return FindAsset(project, name); },
            fields));
        MO_RETURN_IF_ERROR(SetFields(type, fields, &value));
        MO_ASSIGN_OR_RETURN(const std::string text, MadeFileText(types, value));
        return change.Write(path, text);
      });
  MO_RETURN_IF_ERROR(status);
  return ResultOf(project, path);
}

// "path" gets the environment, and a text file next to it tells where it is
// from.
StatusOr<AssetFileResult> FetchEnvironment(const Project& project,
                                           const HttpGet& download,
                                           EditorSession& session,
                                           const FetchRequest& request) {
  const std::string resolution =
      kResolutionNames.at(static_cast<size_t>(request.resolution));
  const std::string wanted =
      request.path.empty()
          ? "environments/" + request.name + "_" + resolution + ".hdr"
          : request.path;
  MO_ASSIGN_OR_RETURN(const std::string path, AssetFilePath(wanted));
  if (!path.ends_with(".hdr")) {
    return Invalid("\"" + path + "\" must end with .hdr");
  }
  // Before the download, which can take long.
  MO_ASSIGN_OR_RETURN(const bool exists, project.files().Exists(path));
  if (exists && !request.overwrite) {
    return Status(StatusCode::kAlreadyExists,
                  "\"" + path + "\" already exists; set overwrite");
  }
  MO_ASSIGN_OR_RETURN(
      const DownloadedEnvironment environment,
      DownloadFromPolyHaven(download, request.name, resolution));
  const Status status = ChangeAssetFiles(
      session, project, [&](AssetFileChange& change) -> Status {
        MO_RETURN_IF_ERROR(change.Write(path, environment.content));
        return change.Write(path + ".license.txt", environment.notice);
      });
  MO_RETURN_IF_ERROR(status);
  return ResultOf(project, path);
}

// ---- Registration ----------------------------------------------------------

constexpr const char* kAssetDoc =
    "Its path, such as models/crate.glb#mesh/Crate, or its ID.";
constexpr const char* kFileDoc =
    "Its path, such as models/crate.glb, or its ID. This is about the whole "
    "file, also if the asset is a part of it.";

void RegisterAssetStructs(TypeRegistry& types) {
  types.Enum<AssetType>("AssetType")
      .Value("mesh", AssetType::kMesh)
      .Value("texture", AssetType::kTexture)
      .Value("environment", AssetType::kEnvironment)
      .Value("material", AssetType::kMaterial)
      .Value("prefab", AssetType::kPrefab)
      .Value("scene", AssetType::kScene)
      .Value("script", AssetType::kScript)
      .Value("audio", AssetType::kAudio)
      .Value("font", AssetType::kFont);
  types.Struct<AssetListRequest>("AssetListRequest")
      .Field("type", &AssetListRequest::type)
      .Field("path", &AssetListRequest::path)
      .Doc("Part of the path.")
      .Field("offset", &AssetListRequest::offset)
      .Range(0, 1e6)
      .Field("limit", &AssetListRequest::limit)
      .Range(1, 1000);
  types.Struct<AssetEntry>("AssetEntry")
      .Field("asset", &AssetEntry::asset)
      .Doc("Use this as it is for fields of components.")
      .Field("type", &AssetEntry::type);
  types.Struct<AssetIssue>("AssetIssue")
      .Field("file", &AssetIssue::file)
      .Field("is_error", &AssetIssue::is_error)
      .Doc("The file could not be imported. Otherwise only a warning.")
      .Field("message", &AssetIssue::message);
  types.Struct<AssetList>("AssetList")
      .Field("assets", &AssetList::assets)
      .Field("total", &AssetList::total)
      .Doc("How many there are on all pages.")
      .Field("next_offset", &AssetList::next_offset)
      .Doc("Where the next page starts, or null on the last one.")
      .Field("problems", &AssetList::problems)
      .Doc("Of all files.");
  types.Struct<AssetRequest>("AssetRequest")
      .Field("asset", &AssetRequest::asset)
      .Doc(kAssetDoc)
      .Required();
  types.Struct<AssetDetails>("AssetDetails")
      .Field("asset", &AssetDetails::asset)
      .Doc("Null if there is none yet, because the file has a mistake.")
      .Field("type", &AssetDetails::type)
      .Field("file", &AssetDetails::file)
      .Field("same_file", &AssetDetails::same_file)
      .Doc("Other assets from the same file.")
      .Field("settings", &AssetDetails::settings)
      .Doc("How the file is imported. Those not listed have their default.")
      .Field("settings_schema", &AssetDetails::settings_schema)
      .Doc("What asset.set_import_settings accepts.")
      .Field("fields", &AssetDetails::fields)
      .Doc(
          "Of a material, mesh or sound that was made in the editor. Those not "
          "listed have their default.")
      .Field("used_by", &AssetDetails::used_by)
      .Doc("Files that refer to it. Scripts, which use paths, are not listed.")
      .Field("problems", &AssetDetails::problems);
  types.Struct<AssetFileResult>("AssetFileResult")
      .Field("file", &AssetFileResult::file)
      .Field("assets", &AssetFileResult::assets)
      .Doc("What was made from the file.")
      .Field("problems", &AssetFileResult::problems);
}

void RegisterFileCommands(CommandRegistry& registry,
                          const std::unique_ptr<Project>& project) {
  TypeRegistry& types = registry.types();
  types.Struct<AssetSettingsRequest>("AssetSettingsRequest")
      .Field("asset", &AssetSettingsRequest::asset)
      .Doc(kFileDoc)
      .Required()
      .Field("settings", &AssetSettingsRequest::settings)
      .Doc(
          "By name; asset.get lists them. Those not listed are unchanged, and "
          "null brings back the default.")
      .Required();
  types.Struct<AssetMoveRequest>("AssetMoveRequest")
      .Field("asset", &AssetMoveRequest::asset)
      .Doc(kFileDoc)
      .Required()
      .Field("path", &AssetMoveRequest::path)
      .Doc("The new path, with the same ending.")
      .Required();
  types.Struct<AssetDeleteRequest>("AssetDeleteRequest")
      .Field("asset", &AssetDeleteRequest::asset)
      .Doc(kFileDoc)
      .Required()
      .Field("force", &AssetDeleteRequest::force)
      .Doc("Deletes it even if something uses it.");
  types.Struct<AssetDeleted>("AssetDeleted")
      .Field("trash_id", &AssetDeleted::trash_id)
      .Doc("For asset.restore.")
      .Field("used_by", &AssetDeleted::used_by)
      .Doc("Files that now refer to nothing.");
  types.Struct<AssetRestoreRequest>("AssetRestoreRequest")
      .Field("trash_id", &AssetRestoreRequest::trash_id)
      .Required();

  registry.Add<AssetListRequest, AssetList>(
      "asset.list", CommandKind::kRead,
      "Lists the assets of the project, and what is wrong with their files. "
      "First imports files that are new or changed.",
      [&project](EditorSession& session, const AssetListRequest& request) {
        return ListAssets(*project, session, request);
      });
  registry.Add<AssetRequest, AssetDetails>(
      "asset.get", CommandKind::kRead,
      "Tells how an asset is imported, what uses it and what is wrong with it.",
      [&project](EditorSession& session, const AssetRequest& request) {
        return GetAsset(*project, session, request);
      });
  registry.Add<AssetSettingsRequest, AssetFileResult>(
      "asset.set_import_settings", CommandKind::kAction,
      "Changes how a file is imported, and imports it again.",
      [&project](EditorSession& session, const AssetSettingsRequest& request) {
        return SetImportSettings(*project, session, request);
      });
  registry.Add<AssetMoveRequest, AssetFileResult>(
      "asset.move", CommandKind::kAction,
      "Moves or renames the file of an asset. Components, materials and "
      "prefabs still find it, but scripts that name its path do not.",
      [&project](EditorSession& session, const AssetMoveRequest& request) {
        return MoveAsset(*project, session, request);
      });
  registry.Add<AssetDeleteRequest, AssetDeleted>(
      "asset.delete", CommandKind::kAction,
      "Moves the file of an asset to the trash. Refuses if something uses it.",
      [&project](EditorSession& session, const AssetDeleteRequest& request) {
        return DeleteAsset(*project, session, request);
      });
  registry.Add<AssetRestoreRequest, AssetFileResult>(
      "asset.restore", CommandKind::kAction,
      "Brings back what asset.delete has deleted.",
      [&project](EditorSession& session, const AssetRestoreRequest& request) {
        return RestoreAsset(*project, session, request);
      });
}

// The commands that create and change files with the fields of T. `name` is
// what the field with these is called.
template <typename T>
void RegisterMadeFile(CommandRegistry& registry,
                      const std::unique_ptr<Project>& project,
                      const MadeFileKind& kind, std::string_view name,
                      std::string_view create_doc, std::string_view set_doc) {
  TypeRegistry& types = registry.types();
  types
      .Struct<MadeFileRequest<T>>(std::string(types.Find<T>()->name) +
                                  "CreateRequest")
      .Field("path", &MadeFileRequest<T>::path)
      .Doc(std::format("Such as {}a{}.", kind.directory, kind.ending))
      .Required()
      .Field(name, &MadeFileRequest<T>::value)
      .Field("overwrite", &MadeFileRequest<T>::overwrite);
  registry.Add<MadeFileRequest<T>, AssetFileResult>(
      kind.create, CommandKind::kAction, create_doc,
      [&project, &types, &kind](EditorSession& session,
                                const MadeFileRequest<T>& request) {
        return CreateMadeFile<T>(*project, types, session, kind, request);
      });
  registry.Add<MadeFileSetRequest, AssetFileResult>(
      kind.set, CommandKind::kAction, set_doc,
      [&project, &types, &kind](EditorSession& session,
                                const MadeFileSetRequest& request) {
        return SetMadeFile<T>(*project, types, session, kind, request);
      });
}

void RegisterMadeFiles(CommandRegistry& registry,
                       const std::unique_ptr<Project>& project) {
  TypeRegistry& types = registry.types();
  RegisterMaterialTypes(types);
  RegisterShapeTypes(types);
  RegisterSoundTypes(types);
  types.Struct<MadeFileSetRequest>("MadeFileSetRequest")
      .Field("asset", &MadeFileSetRequest::asset)
      .Doc("Its path or ID.")
      .Required()
      .Field("fields", &MadeFileSetRequest::fields)
      .Doc("As when it is created. Those not listed are unchanged.")
      .Required();
  RegisterMadeFile<Material>(
      registry, project, *FindMadeFileKind(".material.json"), "material",
      "Creates a material, for the component MeshRenderer.",
      "Changes fields of a material.");
  RegisterMadeFile<Shape>(
      registry, project, *FindMadeFileKind(".mesh.json"), "shape",
      "Creates a mesh, for the component MeshRenderer: a box, sphere, "
      "cylinder, cone, capsule, plane or ring. For other shapes, combine "
      "several entities, or import a model.",
      "Changes fields of a mesh from mesh.create.");
  RegisterMadeFile<Sound>(
      registry, project, *FindMadeFileKind(".sound.json"), "sound",
      "Creates a sound from tones and noise, such as an effect or a simple "
      "tune. Scripts play it with Audio.play.",
      "Changes fields of a sound from sound.create.");
}

}  // namespace

void RegisterAssetCommands(CommandRegistry& registry,
                           const std::unique_ptr<Project>& project,
                           const AssetCommandOptions& options) {
  RegisterAssetStructs(registry.types());
  RegisterFileCommands(registry, project);
  RegisterMadeFiles(registry, project);

  registry.types()
      .Struct<AssetImportRequest>("AssetImportRequest")
      .Field("from", &AssetImportRequest::from)
      .Doc("The absolute path of a file on this computer.")
      .Required()
      .Field("path", &AssetImportRequest::path)
      .Doc("Where to put it, such as models/crate.glb.")
      .Required()
      .Field("settings", &AssetImportRequest::settings)
      .Doc("See asset.set_import_settings.")
      .Field("overwrite", &AssetImportRequest::overwrite)
      .Doc("Replaces files that exist. The asset keeps its ID.");
  registry.Add<AssetImportRequest, AssetFileResult>(
      "asset.import", CommandKind::kAction,
      "Copies a file into the project: .gltf or .glb models, .png or .jpg "
      "textures, .hdr environments, .wav, .ogg, .mp3 or .flac sounds, .ttf or "
      ".otf fonts. The buffers and images of a .gltf file come along.",
      [&project, options](
          EditorSession& session,
          const AssetImportRequest& request) -> StatusOr<AssetFileResult> {
        if (!options.allow_outside_files) {
          return Status(StatusCode::kPermissionDenied,
                        "this editor was started without access to files "
                        "outside the project");
        }
        return ImportAsset(*project, session, request);
      });

  registry.types()
      .Enum<Resolution>("Resolution")
      .Value(kResolutionNames[0], Resolution::k1k)
      .Value(kResolutionNames[1], Resolution::k2k)
      .Value(kResolutionNames[2], Resolution::k4k)
      .Value(kResolutionNames[3], Resolution::k8k);
  registry.types()
      .Struct<FetchRequest>("FetchRequest")
      .Field("name", &FetchRequest::name)
      .Doc(
          "The last part of the address of its page on "
          "https://polyhaven.com/hdris, such as \"kloofendal_43d_clear\".")
      .Required()
      .Field("resolution", &FetchRequest::resolution)
      .Doc("Sharper ones need more memory.")
      .Field("path", &FetchRequest::path)
      .Doc("Where to put it. By default environments/<name>_<resolution>.hdr.")
      .Field("overwrite", &FetchRequest::overwrite);
  registry.Add<FetchRequest, AssetFileResult>(
      "environment.fetch_polyhaven", CommandKind::kAction,
      "Downloads an environment (sky and light) from Poly Haven for the "
      "component Environment. They are free for any use (CC0). Powered by Poly "
      "Haven.",
      [&project, options](EditorSession& session, const FetchRequest& request)
          -> StatusOr<AssetFileResult> {
        if (!options.download) {
          return Status(
              StatusCode::kPermissionDenied,
              "this editor was started without access to the network");
        }
        return FetchEnvironment(*project, options.download, session, request);
      });
}

}  // namespace moengine
