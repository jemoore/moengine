// How the UI changes anything: with commands, like agents.

#ifndef MOENGINE_EDITOR_UI_SRC_UI_COMMANDS_H_
#define MOENGINE_EDITOR_UI_SRC_UI_COMMANDS_H_

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/editor/editor.h"

namespace moengine {

// Collects commands while a frame is drawn and runs them afterwards, so that
// nothing changes under a panel that is being drawn.
class UiCommands {
 public:
  // Editor::Run, with an author.
  using Run =
      std::function<StatusOr<Json>(std::string_view name, const Json& values)>;
  using Done = std::function<void(const Json& result)>;

  // `editor` must outlive this.
  UiCommands(const Editor& editor, Run run)
      : editor_(editor), run_(std::move(run)) {}

  // `done` is called if the command succeeds.
  void Post(std::string name, Json parameters, Done done = {});

  // For commands that a drag runs again and again: replaces what the last one
  // with this key did, so that all of them are one undo step. They must be
  // edits, and each must have everything that differs from the start.
  void PostLive(std::string key, std::string name, Json parameters);
  // The next PostLive begins another undo step, even with an equal key.
  void EndLive() { live_key_.clear(); }

  void RunPosted();

  // What the last command that failed said, until one succeeds.
  const std::string& error() const { return error_; }
  void ClearError() { error_.clear(); }

 private:
  struct Posted {
    std::string name;
    Json parameters;
    Done done;
    std::string live_key;
  };

  uint64_t LastStep() const;
  void RunOne(const Posted& posted);

  const Editor& editor_;
  const Run run_;
  std::vector<Posted> posted_;
  std::string error_;
  std::string live_key_;
  uint64_t live_step_ = 0;  // In the history. 0 if nothing changed.
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_UI_COMMANDS_H_
