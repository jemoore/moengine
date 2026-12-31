// Prefabs: groups of entities that are stored once and copied into scenes.

#ifndef MOENGINE_SCENE_PREFAB_H_
#define MOENGINE_SCENE_PREFAB_H_

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/reflect/references.h"
#include "moengine/reflect/type_info.h"
#include "moengine/scene/component_registry.h"
#include "moengine/scene/entity.h"
#include "moengine/scene/scene.h"

namespace moengine {

inline constexpr int kMaxPrefabDepth = 16;
inline constexpr size_t kMaxPrefabEntities = 100'000;

struct Prefab {
  // The entities, with those of nested prefabs. Has exactly one root.
  std::unique_ptr<const Scene> scene;
  Entity root = kNullEntity;
  int depth = 1;  // 1 without nested prefabs.
  std::vector<std::string> warnings;
};

// Whether `root` or something below it is an instance of this prefab, or of one
// that uses it.
bool UsesPrefab(const Scene& scene, Entity root, const AssetId& prefab);
// The same for a whole scene.
bool UsesPrefab(const Scene& scene, const AssetId& prefab);

// All fields of a component as the prefab has them that `entity` was copied
// from. References inside of the prefab lead to the copies, so what differs
// from the fields of `entity` is what the instance changes. kNotFound if the
// entity is no copy, or if the prefab is missing or has no such component
// there.
StatusOr<Json> FieldsInPrefab(const Scene& scene, Entity entity,
                              const StructInfo& type);

// Loads prefabs, including nested ones, and keeps them for the next use.
class PrefabLibrary {
 public:
  // Returns the content of a prefab file. kNotFound if there is none.
  using Reader = std::function<StatusOr<std::string>(const AssetRef& asset)>;

  // `components` must outlive the library.
  PrefabLibrary(const ComponentRegistry& components, Reader reader)
      : components_(components), reader_(std::move(reader)) {}
  PrefabLibrary(const PrefabLibrary&) = delete;
  PrefabLibrary& operator=(const PrefabLibrary&) = delete;

  // Fails if the file is invalid, if a prefab contains itself, or beyond
  // kMaxPrefabDepth and kMaxPrefabEntities.
  StatusOr<std::shared_ptr<const Prefab>> Load(const AssetRef& asset);

  // Forgets everything, so that changed files are read again. Instances keep
  // what they were made from; save and load a scene to update them.
  void Clear() { loaded_.clear(); }

 private:
  const ComponentRegistry& components_;
  Reader reader_;
  std::unordered_map<AssetId, std::shared_ptr<const Prefab>> loaded_;
  std::vector<AssetId> loading_;  // Outermost first.
};

}  // namespace moengine

#endif  // MOENGINE_SCENE_PREFAB_H_
