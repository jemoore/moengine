// Commands that explain the engine.

#ifndef MOENGINE_EDITOR_ENGINE_COMMANDS_H_
#define MOENGINE_EDITOR_ENGINE_COMMANDS_H_

#include "moengine/editor/command_registry.h"

namespace moengine {

// engine.* and docs.*
void RegisterEngineCommands(CommandRegistry& registry);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_ENGINE_COMMANDS_H_
