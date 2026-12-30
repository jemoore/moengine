// Commands for scenes, entities, components and the history.

#ifndef MOENGINE_EDITOR_SCENE_COMMANDS_H_
#define MOENGINE_EDITOR_SCENE_COMMANDS_H_

#include "moengine/editor/command_registry.h"

namespace moengine {

// scene.*, entity.* and component.*
void RegisterSceneCommands(CommandRegistry& registry);

// edit.*
void RegisterEditCommands(CommandRegistry& registry);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SCENE_COMMANDS_H_
