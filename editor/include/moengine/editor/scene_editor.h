// Changes to a scene that can be undone.

#ifndef MOENGINE_EDITOR_SCENE_EDITOR_H_
#define MOENGINE_EDITOR_SCENE_EDITOR_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/reflect/references.h"
#include "moengine/reflect/type_info.h"
#include "moengine/scene/entity.h"
#include "moengine/scene/entity_snapshot.h"
#include "moengine/scene/prefab.h"
#include "moengine/scene/scene.h"

namespace moengine {

// What a command did to a scene. Refers to entities by ID, because an entity
// gets another handle when it is destroyed and restored.
class SceneEdits {
 public:
  bool empty() const { return changes_.empty(); }

 private:
  friend class SceneEditor;

  struct ComponentChange {
    EntityId entity;
    const StructInfo* type = nullptr;
    // Null where the entity did not have the component.
    std::shared_ptr<const void> before;
    std::shared_ptr<const void> after;
  };
  // An entity with everything below it was added or removed.
  struct EntityChange {
    std::shared_ptr<const EntitySnapshot> entities;
    EntityId parent;  // Nil for a root.
    size_t index = 0;
    bool is_added = false;
  };

  std::vector<std::variant<ComponentChange, EntityChange>> changes_;
};

// The only way for the editor to change its scene. If a function returns an
// error, it has changed nothing.
class SceneEditor {
 public:
  explicit SceneEditor(std::unique_ptr<Scene> scene)
      : scene_(std::move(scene)) {}

  const Scene& scene() const { return *scene_; }

  // Adds an entity, with a random ID if `id` is nil. See Scene::SetParent for
  // `index`.
  StatusOr<Entity> Create(std::string_view name, Entity parent,
                          size_t index = Scene::kLast, EntityId id = {});
  // Adds a copy of an entity and everything below it after the original.
  StatusOr<Entity> Duplicate(Entity entity);
  void Destroy(Entity entity);

  // Adds a copy of a prefab. See Scene::Instantiate.
  StatusOr<Entity> Instantiate(std::shared_ptr<const Prefab> prefab,
                               const AssetRef& asset, std::string_view name,
                               Entity parent, size_t index = Scene::kLast,
                               EntityId id = {});
  // See Scene::UnpackInstance. `entity` stays valid.
  void Unpack(Entity instance_root);
  // Makes an entity and everything below it an instance of `prefab`, which must
  // have been made from them: `sources` tells which entity of the prefab each
  // of them became. All values stay the same, and references to the entities,
  // which get other IDs, are changed. The entity itself keeps its ID.
  StatusOr<Entity> ReplaceByInstance(
      Entity entity, std::shared_ptr<const Prefab> prefab,
      const AssetRef& asset,
      const std::unordered_map<EntityId, EntityId>& sources);
  // Takes each root that has an instance of this prefab from `updated`, which
  // is another version of this scene.
  Status ReplaceUsers(const AssetId& prefab, const Scene& updated);
  // The handles of `entity` and what is below it stay valid.
  Status SetParent(Entity entity, Entity parent, Scene::Keep keep,
                   size_t index = Scene::kLast);

  // See the functions of Scene.
  Status AddComponent(Entity entity, const StructInfo& type,
                      const Json& fields);
  Status SetComponent(Entity entity, const StructInfo& type,
                      const Json& fields);
  Status RemoveComponent(Entity entity, const StructInfo& type);

  // Everything since the last call.
  SceneEdits TakeEdits() { return std::exchange(edits_, {}); }
  // Whether TakeEdits would return something.
  bool has_edits() const { return !edits_.empty(); }

  // `edits` must be what happened last, or what was undone last. Handles to
  // entities that were added, removed or moved become invalid.
  void Undo(const SceneEdits& edits);
  void Redo(const SceneEdits& edits);

  // Changes whenever this entity does, also by undo, and is never the same
  // again. Moving an entity changes everything below it as well.
  int Revision(Entity entity) const;

 private:
  std::shared_ptr<const void> Copy(Entity entity, const StructInfo& type) const;
  // Records that a component is not what it was in `before`.
  void NoteComponent(Entity entity, const StructInfo& type,
                     std::shared_ptr<const void> before);
  // Records that an entity is now there, or will not be any more.
  void NoteEntity(Entity entity, bool is_added);
  void Touch(const EntityId& entity);
  void TouchAll(Entity entity);  // With everything below it.
  // All types that an entity can have.
  std::vector<const StructInfo*> Components() const;
  void Apply(const SceneEdits::ComponentChange& change, bool forward);
  void Apply(const SceneEdits::EntityChange& change, bool forward);

  std::unique_ptr<Scene> scene_;
  SceneEdits edits_;
  int last_revision_ = 0;
  std::unordered_map<EntityId, int> revisions_;  // 0 where missing.
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SCENE_EDITOR_H_
