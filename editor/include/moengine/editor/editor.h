// Everything that an editor consists of, with or without a window.

#ifndef MOENGINE_EDITOR_EDITOR_H_
#define MOENGINE_EDITOR_EDITOR_H_

#include <chrono>
#include <filesystem>
#include <memory>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/job_system.h"
#include "moengine/core/json.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/command_registry.h"
#include "moengine/editor/editor_session.h"
#include "moengine/editor/http.h"
#include "moengine/editor/log_history.h"
#include "moengine/editor/play_mode.h"
#include "moengine/editor/project.h"
#include "moengine/scene/component_registry.h"

namespace moengine {

// Runs commands on the project that is open. Begins without one. Not
// thread-safe.
class Editor {
 public:
  struct Options {
    // These are required, and must outlive the editor.
    Logger* logger = nullptr;
    const LogHistory* log = nullptr;  // What log.read returns.
    JobSystem* jobs = nullptr;
    // See PlayMode::Options.
    decltype(PlayMode::Options::create_renderer) create_renderer;
    // Whether there is a window, so that Update is called and people can play
    // in real time.
    bool interactive = false;
    // Whether they hear the game.
    bool open_audio_device = false;
    // Whether commands may open other projects and import files from elsewhere.
    bool allow_outside_files = true;
    // For environment.fetch_polyhaven, such as HttpsGet. Nothing else uses the
    // network. Without it, nothing does.
    HttpGet download;
    // The export templates, see ExportGame. Empty if there are none.
    std::filesystem::path templates;
    // When test.run stops. Agents often give up on a command after a minute.
    std::chrono::milliseconds test_time_limit = std::chrono::seconds(45);
    // How often changes that are not saved are copied, see
    // EditorSession::SaveRecoveryCopy.
    std::chrono::milliseconds recovery_interval = std::chrono::minutes(2);
    // Called whenever a project was opened. May be missing.
    std::function<void(const Project& project)> on_open;
  };

  explicit Editor(Options options);
  Editor(const Editor&) = delete;
  Editor& operator=(const Editor&) = delete;

  // Closes the current project, even if its scene has changes that are not
  // saved. If this fails because the new one is invalid, nothing has changed.
  Status OpenProject(const std::filesystem::path& directory);

  // Draws with this one from now on, instead of creating another. It must load
  // assets with LoadAsset, and exist for as long as commands run. Call this
  // before a project is open.
  void UseRenderer(Renderer& renderer);
  // An asset of the open project. The only function for every thread.
  StatusOr<std::string> LoadAsset(const AssetId& id) const;
  // Call once per frame, with the time since the last one, if there is a
  // window.
  void Update(std::chrono::nanoseconds real_delta);
  // For the running game, if there is one.
  void SendInput(const InputEvent& event);

  const CommandRegistry& commands() const { return commands_; }

  // See CommandRegistry::Run. Most commands fail without a project.
  StatusOr<Json> Run(std::string_view command, const Json& parameters,
                     std::string_view author);

  // Null without a project.
  const Project* project() const { return project_.get(); }
  EditorSession* session() { return session_.get(); }
  const EditorSession* session() const { return session_.get(); }
  const PlayMode* play() const { return play_.get(); }

 private:
  // For the open project.
  std::unique_ptr<PlayMode> CreatePlayMode(bool is_for_tests) const;
  // For commands that open a project: opens its first scene, too. Returns
  // warnings.
  StatusOr<std::vector<std::string>> OpenWithScene(
      const std::filesystem::path& directory);
  // Called often. Without a window, commands are the only occasion.
  void SaveRecoveryCopyIfDue();
  // Fails if changes would be lost, unless they may be.
  Status CheckDiscard(bool discard_changes) const;
  void RegisterProjectCommands();

  const Options options_;
  ComponentRegistry components_;
  CommandRegistry commands_;
  // Null without a project, and otherwise none of them.
  std::unique_ptr<Project> project_;
  // Held while `project_` is replaced, and shared while LoadAsset uses it.
  mutable std::shared_mutex project_mutex_;
  Renderer* renderer_ = nullptr;  // See UseRenderer.
  std::unique_ptr<PlayMode> play_;
  std::unique_ptr<EditorSession> session_;

  std::chrono::steady_clock::time_point last_recovery_copy_ =
      std::chrono::steady_clock::now();
  bool reported_recovery_ = false;  // That it does not work.
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_EDITOR_H_
