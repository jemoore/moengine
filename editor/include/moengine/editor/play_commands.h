// Commands to run the game, act as its player, and see what happens.

#ifndef MOENGINE_EDITOR_PLAY_COMMANDS_H_
#define MOENGINE_EDITOR_PLAY_COMMANDS_H_

#include "moengine/editor/command_registry.h"
#include "moengine/editor/log_history.h"
#include "moengine/editor/play_mode.h"
#include "moengine/editor/project.h"

namespace moengine {

// play.*, input.* and log.*. After RegisterSceneCommands. The registry must not
// be used after `play` or `log` are gone.
void RegisterPlayCommands(CommandRegistry& registry, PlayMode& play,
                          const LogHistory& log);

// view.* and profile.*
void RegisterViewCommands(CommandRegistry& registry, PlayMode& play);

// script.*
void RegisterScriptCommands(CommandRegistry& registry, const Project& project,
                            PlayMode& play);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_PLAY_COMMANDS_H_
