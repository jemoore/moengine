#include "moengine/scene/component_registry.h"

#include "moengine/scene/components.h"

namespace moengine {

ComponentRegistry::ComponentRegistry() {
  Component<Name>("Name")
      .Doc("What the entity is called. Every entity has this.")
      .Field("name", &Name::name)
      .Doc("Need not be unique.")
      .Field("tags", &Name::tags)
      .Doc("For finding groups of entities.");
  Component<Transform>("Transform")
      .Doc(
          "Where the entity is, relative to its parent. Every entity has this.")
      .Field("position", &Transform::position)
      .Unit("m")
      .Field("rotation", &Transform::rotation)
      .Field("scale", &Transform::scale);
}

const internal::ComponentAccess& ComponentRegistry::Access(
    const StructInfo& info) const {
  const auto it = access_.find(&info);
  MO_CHECK(it != access_.end(), "not a component of this registry");
  return it->second;
}

}  // namespace moengine
