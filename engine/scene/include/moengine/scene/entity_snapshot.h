// Exact copies of entities outside of a scene, for undo and duplicating.

#ifndef MOENGINE_SCENE_ENTITY_SNAPSHOT_H_
#define MOENGINE_SCENE_ENTITY_SNAPSHOT_H_

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

#include "moengine/reflect/references.h"
#include "moengine/reflect/type_info.h"
#include "moengine/scene/scene.h"

namespace moengine {

// An entity with everything below it, including what a scene file could not
// hold. Scene::Capture creates it and Scene::Restore brings it back. Only for
// scenes with the same ComponentRegistry.
class EntitySnapshot {
 public:
  size_t size() const { return items_.size(); }
  EntityId root_id() const { return items_.front().id; }

  // The same entities with new IDs. References among them lead to the copies,
  // and other references stay. Prefab instances stay instances, but a copy of a
  // single part of one becomes an ordinary entity.
  EntitySnapshot WithNewIds() const;

 private:
  friend class Scene;

  struct Member {
    EntityId root;  // Nil if it was not copied from a prefab.
    EntityId source;
  };
  // Can be moved but not copied, because of `instance`. Without that, vectors
  // of some standard libraries try to copy the components, which cannot be
  // copied.
  struct Item {
    EntityId id;
    size_t parent = 0;  // In the list. Without meaning for the first.
    std::vector<std::pair<const StructInfo*, StructInfo::Object>> components;
    Scene::UnknownComponents unknown;
    std::unique_ptr<const PrefabInstance> instance;  // Null for most.
    Member member;
    EntityId missing_parent;  // Nil for most.
  };

  std::vector<Item> items_;  // Parents before children. Never empty.
};

}  // namespace moengine

#endif  // MOENGINE_SCENE_ENTITY_SNAPSHOT_H_
