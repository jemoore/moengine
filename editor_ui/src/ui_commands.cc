#include "ui_commands.h"

#include <utility>

namespace moengine {

void UiCommands::Post(std::string name, Json parameters, Done done) {
  posted_.push_back({.name = std::move(name),
                     .parameters = std::move(parameters),
                     .done = std::move(done),
                     .live_key = {}});
}

void UiCommands::PostLive(std::string key, std::string name, Json parameters) {
  posted_.push_back({.name = std::move(name),
                     .parameters = std::move(parameters),
                     .done = {},
                     .live_key = std::move(key)});
}

uint64_t UiCommands::LastStep() const {
  const EditorSession* const session = editor_.session();
  return session && !session->undo_steps().empty()
             ? session->undo_steps().back().number
             : 0;
}

void UiCommands::RunPosted() {
  // A command can post others, which run in the next frame.
  for (const Posted& posted : std::exchange(posted_, {})) RunOne(posted);
}

void UiCommands::RunOne(const Posted& posted) {
  const bool is_live = !posted.live_key.empty();
  // Not if someone else, such as an agent, has changed something since.
  const bool replaces = is_live && posted.live_key == live_key_ &&
                        live_step_ != 0 && live_step_ == LastStep();
  if (replaces) {
    if (const auto undone = run_("edit.undo", Json::object()); !undone.ok()) {
      error_ = undone.status().message();
      return;
    }
  }
  const uint64_t before = LastStep();
  const StatusOr<Json> result = run_(posted.name, posted.parameters);
  if (!result.ok()) {
    error_ = result.status().message();
    // Back to the last value that was fine.
    if (replaces && run_("edit.redo", Json::object()).ok()) {
      live_step_ = LastStep();
    }
    return;
  }
  error_.clear();
  live_key_ = posted.live_key;
  const uint64_t after = LastStep();
  live_step_ = is_live && after != before ? after : 0;
  if (posted.done) posted.done(*result);
}

}  // namespace moengine
