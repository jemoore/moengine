#include "moengine/editor/editor_session.h"

#include <chrono>
#include <format>
#include <utility>

#include "moengine/assets/content_hash.h"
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
  DropRecoveryCopy();
  editor_ = std::make_unique<SceneEditor>(std::move(scene));
  scene_path_ = std::move(path);
  scene_stamp_.reset();
  scene_hash_.clear();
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
  scene_hash_ = HashContent(text).ToString();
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
  scene_hash_ = HashContent(text).ToString();
  std::vector<std::string> warnings = std::move(loaded->warnings);
  // Without the list, the scene is still good.
  const StatusOr<std::vector<RecoveryCopy>> copies = ListRecoveryCopies();
  if (!copies.ok()) return warnings;
  for (const RecoveryCopy& copy : *copies) {
    if (!copy.scene.empty() && copy.scene != scene_path_) continue;
    warnings.push_back(std::format(
        "the editor ended at {} before changes to {} were saved; scene.restore "
        "brings them back, and scene.delete_copy deletes them (copy {})",
        FormatRecoveryTime(copy.time),
        copy.scene.empty() ? "a new scene" : "this scene", copy.id.ToString()));
  }
  return warnings;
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
  scene_hash_ = HashContent(text).ToString();
  DropRecoveryCopy();
  return OkStatus();
}

Status EditorSession::SaveRecoveryCopy() {
  if (!is_modified()) {
    DropRecoveryCopy();  // Such as after undo.
    return OkStatus();
  }
  if (copy_id_ && copy_position_ == Position()) return OkStatus();
  MO_ASSIGN_OR_RETURN(std::string text, WriteScene(scene()));
  const Uuid id = copy_id_.value_or(Uuid::Random());
  MO_RETURN_IF_ERROR(WriteRecoveryCopy(
      files_, {.id = id,
               .scene = scene_path_,
               .time = std::chrono::floor<std::chrono::seconds>(
                   std::chrono::system_clock::now()),
               .base = scene_hash_,
               .text = std::move(text)}));
  copy_id_ = id;
  copy_position_ = Position();
  return OkStatus();
}

void EditorSession::DropRecoveryCopy() {
  if (!copy_id_) return;
  // If this fails, the user is asked about changes that are not needed.
  [[maybe_unused]] const Status status = RemoveRecoveryCopy(files_, *copy_id_);
  copy_id_.reset();
}

StatusOr<std::vector<RecoveryCopy>> EditorSession::ListRecoveryCopies() const {
  MO_ASSIGN_OR_RETURN(std::vector<RecoveryCopy> copies,
                      moengine::ListRecoveryCopies(files_));
  std::erase_if(copies, [&](const RecoveryCopy& copy) {
    return copy_id_ && copy.id == *copy_id_;
  });
  return copies;
}

StatusOr<std::vector<std::string>> EditorSession::RestoreRecoveryCopy(
    const Uuid& id) {
  MO_ASSIGN_OR_RETURN(RecoveryCopy copy, ReadRecoveryCopy(files_, id));
  std::optional<FileStamp> stamp;
  bool is_current = true;
  if (!copy.scene.empty()) {
    MO_ASSIGN_OR_RETURN(copy.scene, CheckScenePath(copy.scene));
    MO_ASSIGN_OR_RETURN(const bool exists, files_.Exists(copy.scene));
    if (!exists) copy.base.clear();
  }
  if (!copy.base.empty()) {
    const StatusOr<FileStamp> now = files_.Stamp(copy.scene);
    const StatusOr<std::string> file = files_.ReadFile(copy.scene);
    is_current =
        now.ok() && file.ok() && HashContent(*file).ToString() == copy.base;
    // Otherwise, saving asks before it overwrites.
    if (is_current) stamp = *now;
  }
  MO_RETURN_IF_ERROR(RefreshAssets());
  StatusOr<LoadedScene> loaded = ParseScene(components_, copy.text, &prefabs_);
  if (!loaded.ok()) return loaded.status().WithContext("the recovery copy");
  // Restoring its own copy must not delete that.
  if (copy_id_ == id) copy_id_.reset();
  ReplaceScene(std::move(loaded->scene), std::move(copy.scene));
  scene_stamp_ = stamp;
  scene_hash_ = std::move(copy.base);
  saved_position_ = 0;
  copy_id_ = id;
  copy_position_ = Position();
  std::vector<std::string> warnings = std::move(loaded->warnings);
  if (!is_current) {
    warnings.push_back(
        "the file of the scene is not the one that these changes were made to; "
        "saving needs \"overwrite\", and loses what is in that file");
  }
  return warnings;
}

Status EditorSession::DeleteRecoveryCopy(const Uuid& id) {
  // That one still protects what is open.
  if (copy_id_ == id) {
    return Status(StatusCode::kFailedPrecondition,
                  "this is the copy of the open scene; save it instead");
  }
  return RemoveRecoveryCopy(files_, id);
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
