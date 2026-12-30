// Commands for the files of a project that are not scenes or scripts.

#ifndef MOENGINE_EDITOR_ASSET_COMMANDS_H_
#define MOENGINE_EDITOR_ASSET_COMMANDS_H_

#include "moengine/editor/command_registry.h"
#include "moengine/editor/project.h"

namespace moengine {

struct AssetCommandOptions {
  // Whether asset.import may read files outside the project.
  bool allow_outside_files = true;
};

// asset.* and material.*. The registry must not be used after `project` is
// gone. The session must refresh the assets of this project.
void RegisterAssetCommands(CommandRegistry& registry, const Project& project,
                           const AssetCommandOptions& options);

// prefab.*, after RegisterSceneCommands. The same applies.
void RegisterPrefabCommands(CommandRegistry& registry, const Project& project);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_ASSET_COMMANDS_H_
