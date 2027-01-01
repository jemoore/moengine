#include "moengine/editor/editor_session.h"

#include <utility>

#include "moengine/core/check.h"
#include "moengine/scene/scene_file.h"

namespace moengine {
namespace {

constexpr std::string_view kSceneEnding = ".scene.json";

StatusOr<std::string> CheckScenePath(std::string_view path) {
  MO_ASSIGN_OR_RETURN(std::string normalized, NormalizeVirtualPath(path));
  if (!normalized.ends_with(kSceneEnding) || normalized == kSceneEnding ||
      normalized.ends_with("/" + std::string(kSceneEnding))) {
    return Status(StatusCode::kInvalidArgument,
                  "\"" + std::string(path) +
                      "\": the name of a scene must end with .scene.json, such "
                      "as scenes/main.scene.json");
  }
  return normalized;
}

}  // namespace

EditorSession::EditorSession(Options options)
    : files_(std::move(options.files)),
      components_(*options.components),
      prefabs_(components_, std::move(options.read_prefab)),
      refresh_assets_(std::move(options.refresh_assets)),
      find_asset_(std::move(options.find_asset)),
      editor_(
          std::make_unique<SceneEditor>(std::make_unique<Scene>(components_))) {
}

void EditorSession::ReplaceScene(std::unique_ptr<Scene> scene,
                                 std::string path) {
  editor_ = std::make_unique<SceneEditor>(std::move(scene));
  scene_path_ = std::move(path);
  scene_stamp_.reset();
  undo_.clear();
  redo_.clear();
  base_ = ++last_number_;
  saved_position_ = base_;
}

Status EditorSession::CreateScene(std::string_view path) {
  MO_ASSIGN_OR_RETURN(std::string normalized, CheckScenePath(path));
  MO_ASSIGN_OR_RETURN(const bool exists, files_.Exists(normalized));
  if (exists) {
    return Status(StatusCode::kAlreadyExists,
                  "\"" + normalized + "\" already exists");
  }
  auto scene = std::make_unique<Scene>(components_);
  MO_ASSIGN_OR_RETURN(const std::string text, WriteScene(*scene));
  MO_RETURN_IF_ERROR(files_.WriteFile(normalized, text));
  MO_ASSIGN_OR_RETURN(const FileStamp stamp, files_.Stamp(normalized));
  ReplaceScene(std::move(scene), std::move(normalized));
  scene_stamp_ = stamp;
  return OkStatus();
}

StatusOr<std::vector<std::string>> EditorSession::OpenScene(
    std::string_view path) {
  MO_ASSIGN_OR_RETURN(std::string normalized, CheckScenePath(path));
  // Before reading, so that a change in between is noticed when saving.
  MO_ASSIGN_OR_RETURN(const FileStamp stamp, files_.Stamp(normalized));
  MO_ASSIGN_OR_RETURN(const std::string text, files_.ReadFile(normalized));
  // So that it gets the current prefabs.
  MO_RETURN_IF_ERROR(RefreshAssets());
  StatusOr<LoadedScene> loaded = ParseScene(components_, text, &prefabs_);
  if (!loaded.ok()) return loaded.status().WithContext(normalized);
  ReplaceScene(std::move(loaded->scene), std::move(normalized));
  scene_stamp_ = stamp;
  return std::move(loaded->warnings);
}

Status EditorSession::SaveScene(std::string_view path, bool overwrite) {
  if (path.empty() && scene_path_.empty()) {
    return Status(StatusCode::kFailedPrecondition,
                  "the scene has no file yet; give a path");
  }
  MO_ASSIGN_OR_RETURN(std::string normalized,
                      CheckScenePath(path.empty() ? scene_path_ : path));
  MO_ASSIGN_OR_RETURN(const bool exists, files_.Exists(normalized));
  if (exists && !overwrite) {
    if (normalized != scene_path_) {
      return Status(StatusCode::kAlreadyExists,
                    "\"" + normalized + "\" already exists");
    }
    MO_ASSIGN_OR_RETURN(const FileStamp stamp, files_.Stamp(normalized));
    if (stamp != scene_stamp_) {
      return Status(StatusCode::kFailedPrecondition,
                    "\"" + normalized +
                        "\" was changed by another program since it was "
                        "opened; saving would overwrite that");
    }
  }
  MO_ASSIGN_OR_RETURN(const std::string text, WriteScene(scene()));
  MO_RETURN_IF_ERROR(files_.WriteFile(normalized, text));
  scene_path_ = std::move(normalized);
  saved_position_ = Position();
  // Without a stamp, the next save asks before it overwrites.
  const StatusOr<FileStamp> stamp = files_.Stamp(scene_path_);
  scene_stamp_ = stamp.ok() ? std::optional(*stamp) : std::nullopt;
  return OkStatus();
}

Status EditorSession::RefreshAssets() {
  if (refresh_assets_) MO_RETURN_IF_ERROR(refresh_assets_());
  prefabs_.Clear();
  return OkStatus();
}

Status EditorSession::CompleteAssets(const StructInfo& type,
                                     Json& fields) const {
  if (!find_asset_) return OkStatus();
  return CompleteAssetRefs(type, find_asset_, fields);
}

StatusOr<std::vector<std::string>> EditorSession::UpdateInstances(
    const AssetId& prefab) {
  if (!UsesPrefab(scene(), prefab)) return std::vector<std::string>();
  MO_ASSIGN_OR_RETURN(const std::string text, WriteScene(scene()));
  MO_ASSIGN_OR_RETURN(LoadedScene updated,
                      ParseScene(components_, text, &prefabs_));
  MO_RETURN_IF_ERROR(editor_->ReplaceUsers(prefab, *updated.scene));
  return std::move(updated.warnings);
}

void EditorSession::Commit(std::string_view command, std::string_view author) {
  if (!editor_->has_edits()) return;
  redo_.clear();
  if (undo_.size() == kMaxHistory) {
    base_ = undo_.front().number;
    undo_.pop_front();
  }
  undo_.push_back({.command = std::string(command),
                   .author = std::string(author),
                   .edits = editor_->TakeEdits(),
                   .number = ++last_number_});
}

void EditorSession::Rollback() { editor_->Undo(editor_->TakeEdits()); }

StatusOr<const EditorSession::HistoryEntry*> EditorSession::Undo() {
  MO_CHECK(!editor_->has_edits(), "commit or roll back first");
  if (undo_.empty()) {
    return Status(StatusCode::kFailedPrecondition, "there is nothing to undo");
  }
  editor_->Undo(undo_.back().edits);
  redo_.push_back(std::move(undo_.back()));
  undo_.pop_back();
  return &redo_.back();
}

StatusOr<const EditorSession::HistoryEntry*> EditorSession::Redo() {
  MO_CHECK(!editor_->has_edits(), "commit or roll back first");
  if (redo_.empty()) {
    return Status(StatusCode::kFailedPrecondition, "there is nothing to redo");
  }
  editor_->Redo(redo_.back().edits);
  undo_.push_back(std::move(redo_.back()));
  redo_.pop_back();
  return &undo_.back();
}

}  // namespace moengine
