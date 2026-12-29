// Entities and components for scripts.

#ifndef MOENGINE_SCRIPT_SCENE_FUNCTIONS_H_
#define MOENGINE_SCRIPT_SCENE_FUNCTIONS_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <string_view>

#include "moengine/core/status.h"
#include "moengine/reflect/references.h"
#include "moengine/scene/prefab.h"
#include "moengine/scene/scene.h"
#include "moengine/script/function_registry.h"
#include "moengine/script/script_value.h"

namespace moengine {

// What the functions of scripts work on. Can change between calls of scripts.
struct ScriptContext {
  // Without one, functions that need it fail.
  Scene* scene = nullptr;

  // Finds the asset at a path in the project, such as "prefabs/explosion". The
  // ending may be left out. Without this, no asset exists.
  std::function<StatusOr<AssetRef>(std::string_view path)> find_asset;

  // Without this, no prefab can be loaded.
  std::function<StatusOr<std::shared_ptr<const Prefab>>(const AssetRef& asset)>
      load_prefab;

  // Sets properties of the scripts of an entity that was just created. Without
  // this, there are none.
  std::function<Status(Entity entity, const ScriptTable& values)>
      set_properties;

  // Entities that scripts create get IDs that are derived from these, so that
  // they are the same in each run.
  EntityId id_space;
  uint64_t created = 0;
};

// Adds `Scene`, the methods of entities, access to the fields of all
// components, and what `Transform` has beyond its fields. `context` must
// outlive the registry.
void RegisterSceneFunctions(FunctionRegistry& functions,
                            ScriptContext& context);

}  // namespace moengine

#endif  // MOENGINE_SCRIPT_SCENE_FUNCTIONS_H_
