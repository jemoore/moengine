// Commands to run the game, act as its player, and see what happens.

#ifndef MOENGINE_EDITOR_PLAY_COMMANDS_H_
#define MOENGINE_EDITOR_PLAY_COMMANDS_H_

#include <memory>

#include "moengine/editor/command_registry.h"
#include "moengine/editor/log_history.h"
#include "moengine/editor/play_mode.h"
#include "moengine/editor/project.h"

namespace moengine {

// The commands use whatever the pointers own when they run, which must not be
// null except for log.*. The registry must not be used after the pointers or
// `log` are gone.

// play.*, input.* and log.*. After RegisterSceneCommands.
void RegisterPlayCommands(CommandRegistry& registry,
                          const std::unique_ptr<PlayMode>& play,
                          const LogHistory& log);

// view.* and profile.*
void RegisterViewCommands(CommandRegistry& registry,
                          const std::unique_ptr<PlayMode>& play);

// script.*
void RegisterScriptCommands(CommandRegistry& registry,
                            const std::unique_ptr<Project>& project);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_PLAY_COMMANDS_H_
