// Entities, their components and their hierarchy.

#ifndef MOENGINE_SCENE_SCENE_H_
#define MOENGINE_SCENE_SCENE_H_

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "moengine/core/check.h"
#include "moengine/core/json.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/reflect/references.h"
#include "moengine/reflect/type_info.h"
#include "moengine/scene/component_registry.h"
#include "moengine/scene/components.h"
#include "moengine/scene/entity.h"

namespace moengine {

// Data of a component type that this engine does not know. It is kept, so that
// opening and saving a project in the wrong version destroys nothing.
struct UnknownComponent {
  int version = 1;
  Json data;
};

class EntitySnapshot;  // See entity_snapshot.h.
struct Prefab;         // See prefab.h.

// Marks the root of a copy of a prefab.
struct PrefabInstance {
  AssetRef asset;

  // What the entities were copied from. Null if it could not be loaded.
  std::shared_ptr<const Prefab> prefab;

  // Parts of the file that refer to something the prefab lacks, by key. Saving
  // writes them back, so that a missing or changed prefab destroys nothing.
  Json kept = Json::object();
  std::map<std::string, int> kept_versions;  // Of the components in `kept`.
};

// Every entity that was copied from a prefab, including the root.
struct PrefabMember {
  Entity root = kNullEntity;  // Has the PrefabInstance.
  EntityId source;            // Its ID in the prefab.
};

// More would be a mistake or an attack: nested prefabs multiply quickly.
inline constexpr size_t kMaxEntitiesWithPrefabs = 1'000'000;

// Every entity has a Name, a Transform and a place in the hierarchy.
//
// Passing an entity that is not alive is a programmer error, except to IsAlive.
// Check handles that scripts or agents supply first. Not thread-safe.
class Scene {
 public:
  explicit Scene(const ComponentRegistry& components)
      : components_(components) {}
  Scene(const Scene&) = delete;
  Scene& operator=(const Scene&) = delete;

  const ComponentRegistry& components() const { return components_; }

  // ---- Entities ---------------------------------------------------------

  // Adds an entity as the last child of `parent`, or as the last root.
  Entity Create(std::string_view name, Entity parent = kNullEntity);

  // The same, with an ID from a file. Fails if it is nil or in use.
  StatusOr<Entity> CreateWithId(EntityId id, std::string_view name,
                                Entity parent = kNullEntity);

  // Destroys an entity and everything below it. Must not be called from
  // ForEach; use QueueDestroy there.
  void Destroy(Entity entity);

  // Destroys the entity at the next ApplyQueuedDestroys. Until then it is
  // alive.
  void QueueDestroy(Entity entity);
  void ApplyQueuedDestroys();
  // In the order in which they were queued. An entity can be here twice, or no
  // longer be alive.
  std::span<const Entity> queued_destroys() const { return queued_destroys_; }

  bool IsAlive(Entity entity) const { return storage_.valid(entity); }
  EntityId Id(Entity entity) const { return NodeOf(entity).id; }
  StatusOr<Entity> FindById(EntityId id) const;
  size_t size() const { return ids_.size(); }

  // Changes whenever anything in the scene does, and is never the same again.
  // Systems that keep something for each component use this to notice when to
  // look again.
  uint64_t version() const { return version_; }

  // Changes whenever entities are created, destroyed or moved to another
  // parent, which means that InOrder returns something else.
  uint64_t hierarchy_version() const { return hierarchy_version_; }

  // ---- Hierarchy --------------------------------------------------------

  // kNullEntity for a root.
  Entity Parent(Entity entity) const { return NodeOf(entity).parent; }

  // In a stable order. Valid until the hierarchy changes.
  std::span<const Entity> Children(Entity entity) const {
    return NodeOf(entity).children;
  }
  std::span<const Entity> Roots() const { return roots_; }

  // Every entity, parents before children, in the order of the hierarchy.
  std::vector<Entity> InOrder() const;

  enum class Keep {
    kLocal,  // The Transform stays the same, so the entity may move.
    kWorld,  // The entity stays in place, so the Transform changes.
  };

  static constexpr size_t kLast = std::numeric_limits<size_t>::max();

  // Makes `entity` a child of `parent`, or a root if it is kNullEntity. It gets
  // the position `index` among its siblings, or the last one. Fails if it would
  // become its own ancestor, or if no Transform can keep it in place, which
  // happens with uneven scale above it. Also fails for parts of a prefab
  // instance other than its root.
  Status SetParent(Entity entity, Entity parent, Keep keep = Keep::kLocal,
                   size_t index = kLast);

  // The position among the children of its parent, or among the roots.
  size_t SiblingIndex(Entity entity) const;

  // Transforms from the entity's space to world space.
  const Mat4& WorldMatrix(Entity entity) const;

  // ---- Copies ------------------------------------------------------------
  // Defined in entity_snapshot.cc.

  // An exact copy of an entity and everything below it.
  EntitySnapshot Capture(Entity entity) const;

  // Adds the entities of a snapshot, with their IDs. The first gets the
  // position `index` among the children of `parent`. Fails, without adding
  // anything, if an ID is in use or there would be too many entities.
  StatusOr<Entity> Restore(const EntitySnapshot& snapshot, Entity parent,
                           size_t index = kLast);

  // ---- Prefabs ----------------------------------------------------------

  // Adds a copy of `prefab`, whose root gets `id` and `name`. The other IDs are
  // derived from `id`, and references inside the prefab lead to the copies.
  // Fails, without adding anything, if an ID is in use or there would be more
  // than kMaxEntitiesWithPrefabs.
  StatusOr<Entity> Instantiate(std::shared_ptr<const Prefab> prefab,
                               const AssetRef& asset, EntityId id,
                               std::string_view name,
                               Entity parent = kNullEntity);

  // Null unless `entity` is the root of an instance.
  const PrefabInstance* TryGetInstance(Entity entity) const {
    CheckAlive(entity);
    return storage_.try_get<PrefabInstance>(entity);
  }
  // Null unless `entity` was copied from a prefab.
  const PrefabMember* TryGetMember(Entity entity) const {
    CheckAlive(entity);
    return storage_.try_get<PrefabMember>(entity);
  }
  // The copy of the prefab's entity `source`, unless it was destroyed.
  Entity FindMember(Entity instance_root, EntityId source) const;

  // Turns the instance with this root into ordinary entities.
  void UnpackInstance(Entity instance_root);

  // ---- Components, by C++ type ------------------------------------------

  // Adds a component, replacing any that the entity has.
  template <typename T>
  void Set(Entity entity, T value) {
    MO_CHECK(components_.types().Find<T>(), "component is not registered");
    CheckAlive(entity);
    storage_.emplace_or_replace<T>(entity, std::move(value));
    OnChanged<T>(entity);
  }

  // Null if the entity has none. Valid until a component of this type is added
  // or removed.
  template <typename T>
  const T* TryGet(Entity entity) const {
    CheckAlive(entity);
    return storage_.try_get<T>(entity);
  }

  // Calls `edit` with the component, which must exist. All changes go through
  // Set and Edit, so that what depends on the value can be updated.
  template <typename T, std::invocable<T&> Function>
  void Edit(Entity entity, Function&& edit) {
    CheckAlive(entity);
    T* const component = storage_.try_get<T>(entity);
    MO_CHECK(component, "the entity does not have this component");
    std::forward<Function>(edit)(*component);
    OnChanged<T>(entity);
  }

  template <typename T>
  void Remove(Entity entity) {
    static_assert(!std::same_as<T, Name> && !std::same_as<T, Transform>,
                  "every entity needs these");
    CheckNotIterating();
    CheckAlive(entity);
    storage_.remove<T>(entity);
    ++version_;
  }

  // Calls `visit(Entity, const Ts&...)` for each entity that has all of the
  // components, in no particular order. `visit` may create entities and change
  // components, but not remove any.
  template <typename... Ts, typename Function>
  void ForEach(Function&& visit) const {
    const IterationGuard guard(iterating_);
    for (const Entity entity : storage_.view<const Ts...>()) {
      visit(entity, storage_.get<Ts>(entity)...);
    }
  }

  // ---- Components, by description ---------------------------------------
  // For files, the editor, Lua and agents. `type` must be from components().

  bool HasComponent(Entity entity, const StructInfo& type) const;

  // Fails if the entity already has one, or if `fields` is invalid.
  Status AddComponent(Entity entity, const StructInfo& type,
                      const Json& fields = Json::object());

  // See SetFields. Also fails if a referenced entity does not exist.
  Status SetComponent(Entity entity, const StructInfo& type,
                      const Json& fields);

  StatusOr<Json> GetComponent(Entity entity, const StructInfo& type) const;

  // Fails if there is none, and for Name and Transform.
  Status RemoveComponent(Entity entity, const StructInfo& type);

  // Null if the entity has none.
  const void* TryGetRaw(Entity entity, const StructInfo& type) const;

  // Copies a component from `value`, which must be of this type, whether or not
  // the entity has one. Removes it if `value` is null. For undo: the value is
  // not checked, so it must come from a component.
  void PutComponent(Entity entity, const StructInfo& type, const void* value);

  // By name of the type.
  using UnknownComponents = std::map<std::string, UnknownComponent>;
  const UnknownComponents& Unknown(Entity entity) const;
  void SetUnknown(Entity entity, UnknownComponents components);

 private:
  friend class SceneReader;
  friend class SceneWriter;

  // Remembers that a child of an instance's root belongs below a part of the
  // prefab that is missing.
  struct MissingParent {
    EntityId source;
  };

  struct Node {
    EntityId id;
    Entity parent = kNullEntity;
    std::vector<Entity> children;

    // If a node is outdated, so is everything below it.
    mutable bool world_outdated = true;
    mutable Mat4 world = Mat4(1.0f);
  };

  class IterationGuard {
   public:
    explicit IterationGuard(int& count) : count_(count) { ++count_; }
    ~IterationGuard() { --count_; }
    IterationGuard(const IterationGuard&) = delete;
    IterationGuard& operator=(const IterationGuard&) = delete;

   private:
    int& count_;
  };

  void CheckAlive(Entity entity) const {
    MO_CHECK(IsAlive(entity), "the entity is not alive");
  }
  void CheckNotIterating() const {
    MO_CHECK(iterating_ == 0, "not allowed inside ForEach");
  }

  const Node& NodeOf(Entity entity) const {
    CheckAlive(entity);
    return storage_.get<Node>(entity);
  }
  Node& NodeOf(Entity entity) {
    CheckAlive(entity);
    return storage_.get<Node>(entity);
  }

  // The list that contains the children of `parent`, or the roots.
  std::vector<Entity>& ChildList(Entity parent) {
    return parent == kNullEntity ? roots_ : NodeOf(parent).children;
  }

  enum class References { kMustExist, kMayBeMissing };
  Status AddComponent(Entity entity, const StructInfo& type, const Json& fields,
                      References references);
  Status SetComponent(Entity entity, const StructInfo& type, const Json& fields,
                      References references);
  Status CheckReferences(const StructInfo& type, void* object) const;

  template <typename T>
  void OnChanged(Entity entity) {
    ++version_;
    if constexpr (std::same_as<T, Transform>) MarkWorldOutdated(entity);
  }
  void MarkWorldOutdated(Entity entity);
  void MoveToIndex(Entity entity, size_t index);

  const ComponentRegistry& components_;
  internal::EntityStorage storage_;
  std::unordered_map<EntityId, Entity> ids_;
  std::vector<Entity> roots_;
  std::vector<Entity> queued_destroys_;
  uint64_t version_ = 0;
  uint64_t hierarchy_version_ = 0;
  mutable int iterating_ = 0;
};

}  // namespace moengine

#endif  // MOENGINE_SCENE_SCENE_H_
