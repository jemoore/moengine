// Commands that explain the engine.

#ifndef MOENGINE_EDITOR_ENGINE_COMMANDS_H_
#define MOENGINE_EDITOR_ENGINE_COMMANDS_H_

#include "moengine/editor/command_registry.h"
#include "moengine/scene/component_registry.h"

namespace moengine {

// engine.* and docs.*
// `components` must outlive the registry.
void RegisterEngineCommands(CommandRegistry& registry,
                            const ComponentRegistry& components);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_ENGINE_COMMANDS_H_
