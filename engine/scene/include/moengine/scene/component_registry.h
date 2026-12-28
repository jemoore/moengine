// The component types that scenes can hold.

#ifndef MOENGINE_SCENE_COMPONENT_REGISTRY_H_
#define MOENGINE_SCENE_COMPONENT_REGISTRY_H_

#include <entt/entity/registry.hpp>
#include <string_view>
#include <unordered_map>

#include "moengine/core/check.h"
#include "moengine/reflect/type_info.h"
#include "moengine/reflect/type_registry.h"
#include "moengine/scene/entity.h"

namespace moengine {

namespace internal {

using EntityStorage = entt::basic_registry<Entity>;

// Access to components of a type that is not known at compile time.
struct ComponentAccess {
  void* (*add)(EntityStorage& storage, Entity entity) = nullptr;  // Default.
  const void* (*try_get)(const EntityStorage& storage, Entity entity) = nullptr;
  void (*remove)(EntityStorage& storage, Entity entity) = nullptr;
};

}  // namespace internal

// Name and Transform are registered from the start. Register everything else
// before creating the first scene. Must outlive all scenes that use it.
class ComponentRegistry {
 public:
  ComponentRegistry();
  ComponentRegistry(const ComponentRegistry&) = delete;
  ComponentRegistry& operator=(const ComponentRegistry&) = delete;

  // See TypeRegistry::Component.
  template <typename T>
  StructBuilder<T> Component(std::string_view name, int version = 1) {
    StructBuilder<T> builder = types_.Component<T>(name, version);
    access_[types_.Find<T>()] = {
        .add = [](internal::EntityStorage& storage, Entity entity) -> void* {
          return &storage.emplace<T>(entity);
        },
        .try_get = [](const internal::EntityStorage& storage, Entity entity)
            -> const void* { return storage.try_get<T>(entity); },
        .remove = [](internal::EntityStorage& storage,
                     Entity entity) { storage.remove<T>(entity); }};
    return builder;
  }

  // For the enums and structs that components contain.
  TypeRegistry& types() { return types_; }
  const TypeRegistry& types() const { return types_; }

  // `info` must be a component of this registry.
  const internal::ComponentAccess& Access(const StructInfo& info) const;

 private:
  TypeRegistry types_;
  std::unordered_map<const StructInfo*, internal::ComponentAccess> access_;
};

}  // namespace moengine

#endif  // MOENGINE_SCENE_COMPONENT_REGISTRY_H_
