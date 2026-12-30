// Commands for the files of a project that are not scenes or scripts.

#ifndef MOENGINE_EDITOR_ASSET_COMMANDS_H_
#define MOENGINE_EDITOR_ASSET_COMMANDS_H_

#include <memory>

#include "moengine/editor/command_registry.h"
#include "moengine/editor/http.h"
#include "moengine/editor/project.h"

namespace moengine {

struct AssetCommandOptions {
  // Whether asset.import may read files outside the project.
  bool allow_outside_files = true;
  // How environment.fetch_polyhaven gets files. Without it, that fails.
  HttpGet download;
};

// asset.*, material.* and environment.*. They use the project that `project`
// owns when they run, and the session must refresh its assets. The registry
// must not be used after the pointer is gone.
void RegisterAssetCommands(CommandRegistry& registry,
                           const std::unique_ptr<Project>& project,
                           const AssetCommandOptions& options);

// prefab.*, after RegisterSceneCommands. The same applies.
void RegisterPrefabCommands(CommandRegistry& registry,
                            const std::unique_ptr<Project>& project);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_ASSET_COMMANDS_H_
