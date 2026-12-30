#include "asset_files.h"

#include <algorithm>
#include <utility>

#include "moengine/core/file_system.h"
#include "moengine/reflect/suggest.h"

namespace moengine {
namespace {

std::string MetaPath(const std::string& path) {
  return path + std::string(kMetaEnding);
}

}  // namespace

StatusOr<std::string> AssetFilePath(std::string_view path) {
  if (path.starts_with(kAssetsDirectory)) {
    path.remove_prefix(kAssetsDirectory.size());
  }
  MO_ASSIGN_OR_RETURN(const std::string normalized, NormalizeVirtualPath(path));
  if (normalized.empty() || normalized.ends_with(kMetaEnding) ||
      normalized.starts_with('.') ||
      normalized.find("/.") != std::string::npos) {
    return Status(
        StatusCode::kInvalidArgument,
        "\"" + std::string(path) + "\" cannot be the path of an asset");
  }
  return std::string(kAssetsDirectory) + normalized;
}

StatusOr<AssetRef> FindAsset(const Project& project, std::string_view text) {
  const AssetPipeline& assets = project.assets();
  if (const StatusOr<AssetId> id = AssetId::Parse(text); id.ok()) {
    if (const AssetInfo* const asset = assets.Find(*id)) {
      return AssetRef{.id = asset->id, .path = asset->path};
    }
  }
  std::string_view path = text;
  if (path.starts_with(kAssetsDirectory)) {
    path.remove_prefix(kAssetsDirectory.size());
  }
  const std::vector<const AssetInfo*> list = assets.List();
  std::vector<std::string_view> paths;
  paths.reserve(list.size());
  for (const AssetInfo* const asset : list) {
    if (asset->path == path) {
      return AssetRef{.id = asset->id, .path = asset->path};
    }
    paths.push_back(asset->path);
  }
  return Status(StatusCode::kNotFound, "there is no asset \"" +
                                           std::string(text) + "\"" +
                                           DidYouMean(path, paths));
}

StatusOr<AssetRef> AssetFromFile(const Project& project,
                                 std::string_view path) {
  const std::optional<AssetSource> source = project.assets().FindSource(path);
  if (source) {
    const AssetInfo* found = project.assets().Find(source->id);
    const std::string prefix =
        source->path.substr(kAssetsDirectory.size()) + "#";
    for (const AssetInfo* const asset : project.assets().List()) {
      if (!found && asset->path.starts_with(prefix)) found = asset;
    }
    if (found) return AssetRef{.id = found->id, .path = found->path};
  }
  return Status(StatusCode::kNotFound,
                "no asset was made from \"" + std::string(path) + "\"");
}

StatusOr<AssetFileChange> AssetFileChange::Begin(EditorSession& session,
                                                 const Project& project) {
  MO_RETURN_IF_ERROR(session.RefreshAssets());
  return AssetFileChange(session, project);
}

Status AssetFileChange::Remember(const std::string& path) {
  if (before_.contains(path)) return OkStatus();
  MO_ASSIGN_OR_RETURN(const bool exists, project_.files().Exists(path));
  std::optional<std::string> content;
  if (exists) {
    MO_ASSIGN_OR_RETURN(content, project_.files().ReadFile(path));
  }
  before_.emplace(path, std::move(content));
  return OkStatus();
}

Status AssetFileChange::Write(const std::string& path,
                              std::string_view content) {
  MO_RETURN_IF_ERROR(Remember(path));
  // A new file gets this when it is imported.
  if (!path.ends_with(kMetaEnding)) {
    MO_RETURN_IF_ERROR(Remember(MetaPath(path)));
  }
  return project_.files().WriteFile(path, content);
}

Status AssetFileChange::Remove(const std::string& path) {
  MO_RETURN_IF_ERROR(Remember(path));
  return project_.files().RemoveFile(path);
}

Status AssetFileChange::Finish() {
  Status status = session_.RefreshAssets();
  if (status.ok()) {
    std::string errors;
    for (const AssetProblem& problem : project_.problems()) {
      // Every file that was changed is here with its .meta file.
      const bool is_known =
          !before_.contains(MetaPath(problem.path)) &&
          std::ranges::find(known_problems_, problem) != known_problems_.end();
      if (!problem.is_error || is_known) continue;
      errors +=
          (errors.empty() ? "" : "\n") + problem.path + ": " + problem.message;
    }
    if (errors.empty()) return OkStatus();
    status = Status(StatusCode::kInvalidArgument, std::move(errors));
  }
  Revert();
  return status;
}

void AssetFileChange::Revert() {
  // As far as possible: there is nothing better to do if the disk fails.
  for (const auto& [path, content] : before_) {
    if (content) {
      static_cast<void>(project_.files().WriteFile(path, *content));
    } else if (const StatusOr<bool> exists = project_.files().Exists(path);
               exists.ok() && *exists) {
      static_cast<void>(project_.files().RemoveFile(path));
    }
  }
  static_cast<void>(session_.RefreshAssets());
}

}  // namespace moengine
