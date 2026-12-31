// Everything that an editor consists of, with or without a window.

#ifndef MOENGINE_EDITOR_EDITOR_H_
#define MOENGINE_EDITOR_EDITOR_H_

#include <chrono>
#include <filesystem>
#include <memory>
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
    // Whether commands may open other projects and import files from elsewhere.
    bool allow_outside_files = true;
    // For environment.fetch_polyhaven, such as HttpsGet. Nothing else uses the
    // network. Without it, nothing does.
    HttpGet download;
    // When test.run stops. Agents often give up on a command after a minute.
    std::chrono::milliseconds test_time_limit = std::chrono::seconds(45);
  };

  explicit Editor(Options options);
  Editor(const Editor&) = delete;
  Editor& operator=(const Editor&) = delete;

  // Closes the current project, even if its scene has changes that are not
  // saved. If this fails because the new one is invalid, nothing has changed.
  Status OpenProject(const std::filesystem::path& directory);

  const CommandRegistry& commands() const { return commands_; }

  // See CommandRegistry::Run. Most commands fail without a project.
  StatusOr<Json> Run(std::string_view command, const Json& parameters,
                     std::string_view author);

  // Null without a project.
  const Project* project() const { return project_.get(); }
  EditorSession* session() { return session_.get(); }
  const EditorSession* session() const { return session_.get(); }

 private:
  // For the open project.
  std::unique_ptr<PlayMode> CreatePlayMode() const;
  // For commands that open a project: opens its first scene, too. Returns
  // warnings.
  StatusOr<std::vector<std::string>> OpenWithScene(
      const std::filesystem::path& directory);
  // Fails if changes would be lost, unless they may be.
  Status CheckDiscard(bool discard_changes) const;
  void RegisterProjectCommands();

  const Options options_;
  ComponentRegistry components_;
  CommandRegistry commands_;
  // Null without a project, and otherwise none of them.
  std::unique_ptr<Project> project_;
  std::unique_ptr<PlayMode> play_;
  std::unique_ptr<EditorSession> session_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_EDITOR_H_
