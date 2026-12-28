// Scenes as JSON text. See docs/design/03-assets-scenes-export.md, section 5.

#ifndef MOENGINE_SCENE_SCENE_FILE_H_
#define MOENGINE_SCENE_SCENE_FILE_H_

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/status.h"
#include "moengine/scene/component_registry.h"
#include "moengine/scene/prefab.h"
#include "moengine/scene/scene.h"

namespace moengine {

struct LoadedScene {
  std::unique_ptr<Scene> scene;
  // Problems that did not prevent loading, such as unknown components.
  std::vector<std::string> warnings;
};

// Creates a scene from a file's content. Data from older versions is upgraded.
// Fails without a partial result if anything is invalid. `components` must
// outlive the scene.
//
// Copies the prefabs that the scene uses from `prefabs`. If one cannot be
// loaded, or if `prefabs` is null, the instance consists of its root only, with
// a warning.
StatusOr<LoadedScene> ParseScene(const ComponentRegistry& components,
                                 std::string_view text,
                                 PrefabLibrary* prefabs = nullptr);

// The same for a prefab file, which has exactly one root. Nested prefabs may be
// missing, but not invalid. PrefabLibrary::Load is the usual way to call this.
StatusOr<Prefab> ParsePrefab(const ComponentRegistry& components,
                             std::string_view text, PrefabLibrary* prefabs);

// Equal scenes give equal text. Of prefab instances, only the differences from
// the prefab are written. Fails if a component holds a value that cannot be
// stored, such as NaN.
StatusOr<std::string> WriteScene(const Scene& scene);

// The same for a prefab file. Fails unless the scene has exactly one root.
StatusOr<std::string> WritePrefab(const Scene& scene);

}  // namespace moengine

#endif  // MOENGINE_SCENE_SCENE_FILE_H_
