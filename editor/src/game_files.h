// Finds out which files a game needs.

#ifndef MOENGINE_EDITOR_SRC_GAME_FILES_H_
#define MOENGINE_EDITOR_SRC_GAME_FILES_H_

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/status.h"
#include "moengine/editor/asset_pipeline.h"
#include "moengine/reflect/references.h"
#include "moengine/runtime/project_settings.h"

namespace moengine {

struct GameFiles {
  std::map<std::string, std::string> scenes;  // Their text by path.
  std::vector<AssetRef> assets;               // By path.
  // Scenes and assets that nothing seems to use. By path.
  std::vector<std::string> left_out;
  // Entries of ExportSettings::always_include that fit nothing.
  std::vector<std::string> not_found;
};

// What can be in an exported game.
struct ProjectFiles {
  std::vector<std::string> scenes;
  std::vector<AssetInfo> assets;
  std::function<StatusOr<std::string>(const std::string& path)> read_scene;
  // Returns a cooked file.
  std::function<StatusOr<std::string>(const AssetId& id)> load_asset;
};

// Begins with the start scene and `always_include`, and follows all references.
//
// Scripts refer to assets and scenes by path. Each string in them that is such
// a path counts. If it is only the beginning of some, all of these count,
// because of scripts like `"audio/step" .. number`. That still cannot find
// everything, so `left_out` is for people and agents to look at.
StatusOr<GameFiles> CollectGameFiles(const ProjectFiles& files,
                                     const ProjectSettings& settings);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_GAME_FILES_H_
