// The complete state of the editor, without its window.

#ifndef MOENGINE_EDITOR_EDITOR_SESSION_H_
#define MOENGINE_EDITOR_EDITOR_SESSION_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/file_system.h"
#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/editor/recovery.h"
#include "moengine/editor/scene_editor.h"
#include "moengine/reflect/fields.h"
#include "moengine/scene/component_registry.h"
#include "moengine/scene/prefab.h"

namespace moengine {

// The window, agents and the command line all change this through commands, see
// command_registry.h. Not thread-safe.
class EditorSession {
 public:
  struct Options {
    FileSystem files;                               // The project.
    const ComponentRegistry* components = nullptr;  // Must outlive the session.
    PrefabLibrary::Reader read_prefab;
    // Imports what is new or changed. May be missing.
    std::function<Status()> refresh_assets;
    // By path. May be missing.
    AssetFinder find_asset;
  };

  // One step of the history.
  struct HistoryEntry {
    std::string command;
    std::string author;  // Who ran it, such as "agent".
    SceneEdits edits;
    uint64_t number = 0;  // Unique, and never 0.
  };

  static constexpr size_t kMaxHistory = 1'000;

  // Starts with an empty scene that has no file.
  explicit EditorSession(Options options);
  EditorSession(const EditorSession&) = delete;
  EditorSession& operator=(const EditorSession&) = delete;

  const FileSystem& files() const { return files_; }
  const ComponentRegistry& components() const { return components_; }

  // ---- The scene --------------------------------------------------------

  const Scene& scene() const { return editor_->scene(); }
  // Changes belong to the running command, see Commit.
  SceneEditor& editor() { return *editor_; }
  const SceneEditor& editor() const { return *editor_; }

  // Such as "scenes/main.scene.json". Empty if the scene has no file yet.
  const std::string& scene_path() const { return scene_path_; }
  // Whether something would be lost by opening another scene.
  bool is_modified() const { return Position() != saved_position_; }

  // Replaces the scene, even if it is modified, and forgets the history. A new
  // scene is empty, and is saved at once. Returns warnings, see LoadedScene.
  // They also tell if there are recovery copies of the scene.
  Status CreateScene(std::string_view path);
  StatusOr<std::vector<std::string>> OpenScene(std::string_view path);

  // Saves the scene, as `path` from now on unless that is empty. Without
  // `overwrite`, refuses to replace a file that this scene did not come from,
  // or that has changed since.
  Status SaveScene(std::string_view path, bool overwrite);

  // ---- Recovery copies --------------------------------------------------

  // Keeps the changes that are not saved in a file, in case the editor ends
  // without saving. Does nothing if that has them already. The file goes away
  // when the scene is saved or replaced.
  Status SaveRecoveryCopy();
  // For when the user does not want to keep the changes.
  void DropRecoveryCopy();
  // Those that are left from before, for all scenes, the latest first.
  StatusOr<std::vector<RecoveryCopy>> ListRecoveryCopies() const;
  // Replaces the scene by a copy, as changes to its file that are not saved.
  // Returns warnings, see LoadedScene.
  StatusOr<std::vector<std::string>> RestoreRecoveryCopy(const Uuid& id);
  Status DeleteRecoveryCopy(const Uuid& id);

  // ---- Assets -----------------------------------------------------------

  // Imports what is new or changed, and reads prefabs again when they are used
  // the next time. Instances in the scene stay as they are.
  Status RefreshAssets();
  // Gives assets that a command got only as a path their ID. `fields` belong to
  // `type`, such as a component. See CompleteAssetRefs.
  Status CompleteAssets(const StructInfo& type, Json& fields) const;
  PrefabLibrary& prefabs() { return prefabs_; }

  // Makes the instances of a prefab what they would be if the scene was saved
  // and opened again, also where it is part of other prefabs. This is an edit.
  // Returns warnings, see LoadedScene.
  StatusOr<std::vector<std::string>> UpdateInstances(const AssetId& prefab);

  // ---- History ----------------------------------------------------------

  // Makes the changes since the last call one step. Does nothing without any.
  void Commit(std::string_view command, std::string_view author);
  // Takes back the changes since the last Commit.
  void Rollback();

  // What Undo and Redo would use next, last.
  const std::deque<HistoryEntry>& undo_steps() const { return undo_; }
  const std::deque<HistoryEntry>& redo_steps() const { return redo_; }

  // Return the step, or kFailedPrecondition if there is none.
  StatusOr<const HistoryEntry*> Undo();
  StatusOr<const HistoryEntry*> Redo();

 private:
  // Differs for each state of the scene that the history can reach.
  uint64_t Position() const {
    return undo_.empty() ? base_ : undo_.back().number;
  }
  void ReplaceScene(std::unique_ptr<Scene> scene, std::string path);

  const FileSystem files_;
  const ComponentRegistry& components_;
  PrefabLibrary prefabs_;
  const std::function<Status()> refresh_assets_;
  const AssetFinder find_asset_;
  std::unique_ptr<SceneEditor> editor_;  // Never null.
  std::string scene_path_;
  // Of the file when it was last read or written.
  std::optional<FileStamp> scene_stamp_;
  std::string scene_hash_;  // Also of that file. Empty without one.

  std::deque<HistoryEntry> undo_;
  std::deque<HistoryEntry> redo_;
  uint64_t last_number_ = 0;
  uint64_t base_ = 0;            // The position before the first step.
  uint64_t saved_position_ = 0;  // 0 if the history does not have it.

  // What SaveRecoveryCopy has written.
  std::optional<Uuid> copy_id_;
  uint64_t copy_position_ = 0;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_EDITOR_SESSION_H_
