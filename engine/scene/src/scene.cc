#include "moengine/scene/scene.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "moengine/reflect/fields.h"

namespace moengine {

// Loops here use a list instead of recursion: a file can nest entities deeper
// than the stack allows.

Entity Scene::Create(std::string_view name, Entity parent) {
  StatusOr<Entity> entity = CreateWithId(EntityId::Random(), name, parent);
  MO_CHECK(entity.ok(), "random IDs do not repeat");
  return *entity;
}

StatusOr<Entity> Scene::CreateWithId(EntityId id, std::string_view name,
                                     Entity parent) {
  if (parent != kNullEntity) CheckAlive(parent);
  if (id.is_nil()) {
    return Status(StatusCode::kInvalidArgument, "an entity needs an ID");
  }
  if (ids_.contains(id)) {
    return Status(StatusCode::kAlreadyExists,
                  "entity ID " + id.ToString() + " is already in use");
  }
  const Entity entity = storage_.create();
  storage_.emplace<Node>(entity, Node{.id = id, .parent = parent});
  storage_.emplace<Name>(entity, Name{.name = std::string(name)});
  storage_.emplace<Transform>(entity);
  ids_.emplace(id, entity);
  ChildList(parent).push_back(entity);
  ++version_;
  ++hierarchy_version_;
  return entity;
}

void Scene::Destroy(Entity entity) {
  CheckNotIterating();
  ++version_;
  ++hierarchy_version_;
  std::erase(ChildList(Parent(entity)), entity);
  std::vector<Entity> remaining = {entity};
  while (!remaining.empty()) {
    const Entity next = remaining.back();
    remaining.pop_back();
    const Node& node = NodeOf(next);
    remaining.insert(remaining.end(), node.children.begin(),
                     node.children.end());
    ids_.erase(node.id);
    storage_.destroy(next);
  }
}

void Scene::QueueDestroy(Entity entity) {
  CheckAlive(entity);
  queued_destroys_.push_back(entity);
}

void Scene::ApplyQueuedDestroys() {
  for (const Entity entity : std::exchange(queued_destroys_, {})) {
    // It may be gone already, with a parent or because it was queued twice.
    if (IsAlive(entity)) Destroy(entity);
  }
}

StatusOr<Entity> Scene::FindById(EntityId id) const {
  const auto it = ids_.find(id);
  if (it == ids_.end()) {
    return Status(StatusCode::kNotFound, "no entity has ID " + id.ToString());
  }
  return it->second;
}

std::vector<Entity> Scene::InOrder() const {
  std::vector<Entity> result;
  result.reserve(size());
  std::vector<Entity> remaining(roots_.rbegin(), roots_.rend());
  while (!remaining.empty()) {
    const Entity entity = remaining.back();
    remaining.pop_back();
    result.push_back(entity);
    const std::vector<Entity>& children = NodeOf(entity).children;
    remaining.insert(remaining.end(), children.rbegin(), children.rend());
  }
  return result;
}

Status Scene::SetParent(Entity entity, Entity parent, Keep keep, size_t index) {
  CheckAlive(entity);
  for (Entity above = parent; above != kNullEntity; above = Parent(above)) {
    if (above == entity) {
      return Status(StatusCode::kFailedPrecondition,
                    "an entity cannot be below itself");
    }
  }
  if (const PrefabMember* const member = TryGetMember(entity);
      member && member->root != entity) {
    return Status(StatusCode::kFailedPrecondition,
                  "a part of a prefab instance cannot get another parent; "
                  "unpack the instance first");
  }
  if (keep == Keep::kWorld) {
    Mat4 local = WorldMatrix(entity);
    if (parent != kNullEntity) {
      local = glm::inverse(WorldMatrix(parent)) * local;
    }
    const std::optional<Trs> trs = DecomposeTrs(local);
    if (!trs) {
      return Status(StatusCode::kFailedPrecondition,
                    "cannot keep the entity in place, because of the scale of "
                    "the entities above it");
    }
    storage_.get<Transform>(entity) = {.position = trs->position,
                                       .rotation = trs->rotation,
                                       .scale = trs->scale};
  }
  Node& node = NodeOf(entity);
  std::erase(ChildList(node.parent), entity);
  ChildList(parent).push_back(entity);
  node.parent = parent;
  MoveToIndex(entity, index);
  storage_.remove<MissingParent>(entity);
  ++version_;
  ++hierarchy_version_;
  MarkWorldOutdated(entity);
  return OkStatus();
}

void Scene::MarkWorldOutdated(Entity entity) {
  std::vector<Entity> remaining = {entity};
  while (!remaining.empty()) {
    const Node& node = NodeOf(remaining.back());
    remaining.pop_back();
    if (node.world_outdated) continue;
    node.world_outdated = true;
    remaining.insert(remaining.end(), node.children.begin(),
                     node.children.end());
  }
}

const Mat4& Scene::WorldMatrix(Entity entity) const {
  std::vector<Entity> outdated;
  for (Entity e = entity; e != kNullEntity && NodeOf(e).world_outdated;
       e = Parent(e)) {
    outdated.push_back(e);
  }
  for (auto it = outdated.rbegin(); it != outdated.rend(); ++it) {
    const Node& node = NodeOf(*it);
    const Transform& transform = storage_.get<Transform>(*it);
    const Mat4 local = ComposeTrs({.position = transform.position,
                                   .rotation = transform.rotation,
                                   .scale = transform.scale});
    node.world =
        node.parent == kNullEntity ? local : NodeOf(node.parent).world * local;
    node.world_outdated = false;
  }
  return NodeOf(entity).world;
}

const void* Scene::TryGetRaw(Entity entity, const StructInfo& type) const {
  CheckAlive(entity);
  return components_.Access(type).try_get(storage_, entity);
}

bool Scene::HasComponent(Entity entity, const StructInfo& type) const {
  return TryGetRaw(entity, type) != nullptr;
}

Status Scene::CheckReferences(const StructInfo& type, void* object) const {
  Status status;
  VisitEntityRefs(type, object, [&](const EntityId& id) {
    if (status.ok() && !id.is_nil() && !ids_.contains(id)) {
      status = Status(StatusCode::kNotFound,
                      type.name + ": no entity has ID " + id.ToString());
    }
  });
  return status;
}

Status Scene::AddComponent(Entity entity, const StructInfo& type,
                           const Json& fields) {
  return AddComponent(entity, type, fields, References::kMustExist);
}

Status Scene::AddComponent(Entity entity, const StructInfo& type,
                           const Json& fields, References references) {
  if (HasComponent(entity, type)) {
    return Status(StatusCode::kAlreadyExists,
                  "the entity already has a " + type.name);
  }
  const StructInfo::Object value = type.make();
  MO_RETURN_IF_ERROR(SetFields(type, fields, value.get()));
  if (references == References::kMustExist) {
    MO_RETURN_IF_ERROR(CheckReferences(type, value.get()));
  }
  type.move_assign(components_.Access(type).add(storage_, entity), value.get());
  ++version_;
  return OkStatus();
}

Status Scene::SetComponent(Entity entity, const StructInfo& type,
                           const Json& fields) {
  return SetComponent(entity, type, fields, References::kMustExist);
}

Status Scene::SetComponent(Entity entity, const StructInfo& type,
                           const Json& fields, References references) {
  const void* const current = TryGetRaw(entity, type);
  if (!current) {
    return Status(StatusCode::kNotFound, "the entity has no " + type.name);
  }
  const StructInfo::Object changed = type.clone(current);
  MO_RETURN_IF_ERROR(SetFields(type, fields, changed.get()));
  if (references == References::kMustExist) {
    MO_RETURN_IF_ERROR(CheckReferences(type, changed.get()));
  }
  // The scene owns the component and is not const here.
  type.move_assign(const_cast<void*>(current), changed.get());
  ++version_;
  if (&type == components_.types().Find<Transform>()) MarkWorldOutdated(entity);
  return OkStatus();
}

StatusOr<Json> Scene::GetComponent(Entity entity,
                                   const StructInfo& type) const {
  const void* const component = TryGetRaw(entity, type);
  if (!component) {
    return Status(StatusCode::kNotFound, "the entity has no " + type.name);
  }
  return GetFields(type, component, FieldSelection::kAll);
}

Status Scene::RemoveComponent(Entity entity, const StructInfo& type) {
  CheckNotIterating();
  if (&type == components_.types().Find<Name>() ||
      &type == components_.types().Find<Transform>()) {
    return Status(StatusCode::kFailedPrecondition,
                  "every entity needs a " + type.name);
  }
  if (!HasComponent(entity, type)) {
    return Status(StatusCode::kNotFound, "the entity has no " + type.name);
  }
  components_.Access(type).remove(storage_, entity);
  ++version_;
  return OkStatus();
}

const Scene::UnknownComponents& Scene::Unknown(Entity entity) const {
  CheckAlive(entity);
  static const UnknownComponents none;
  const auto* const unknown = storage_.try_get<UnknownComponents>(entity);
  return unknown ? *unknown : none;
}

void Scene::SetUnknown(Entity entity, UnknownComponents components) {
  CheckAlive(entity);
  storage_.emplace_or_replace<UnknownComponents>(entity, std::move(components));
}

}  // namespace moengine
