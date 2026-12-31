#include "moengine/scene/prefab.h"

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "moengine/core/check.h"
#include "moengine/reflect/fields.h"
#include "moengine/scene/scene_file.h"

namespace moengine {

StatusOr<Entity> Scene::Instantiate(std::shared_ptr<const Prefab> prefab,
                                    const AssetRef& asset, EntityId id,
                                    std::string_view name, Entity parent) {
  MO_CHECK(prefab, "there is no prefab");
  const Scene& from = *prefab->scene;
  MO_CHECK(&from.components_ == &components_, "different component types");
  if (parent != kNullEntity) CheckAlive(parent);
  if (from.size() > kMaxEntitiesWithPrefabs ||
      size() > kMaxEntitiesWithPrefabs - from.size()) {
    return Status(StatusCode::kResourceExhausted,
                  "too many entities; the limit with prefabs is " +
                      std::to_string(kMaxEntitiesWithPrefabs));
  }

  const std::vector<Entity> sources = from.InOrder();
  std::unordered_map<EntityId, EntityId> new_ids;
  for (const Entity source : sources) {
    const EntityId source_id = from.Id(source);
    const EntityId new_id =
        source == prefab->root ? id : EntityId::Derive(id, source_id);
    if (new_id.is_nil()) {
      return Status(StatusCode::kInvalidArgument, "an entity needs an ID");
    }
    if (ids_.contains(new_id)) {
      return Status(StatusCode::kAlreadyExists,
                    "entity ID " + new_id.ToString() + " is already in use");
    }
    new_ids.emplace(source_id, new_id);
  }

  Entity root = kNullEntity;
  std::unordered_map<Entity, Entity> copies;
  for (const Entity source : sources) {
    const bool is_root = source == prefab->root;
    const Name& source_name = *from.TryGet<Name>(source);
    StatusOr<Entity> created = CreateWithId(
        new_ids.at(from.Id(source)), is_root ? name : source_name.name,
        is_root ? parent : copies.at(from.Parent(source)));
    MO_CHECK(created.ok(), "IDs were checked before");
    const Entity copy = *created;
    copies.emplace(source, copy);
    if (is_root) root = copy;

    storage_.get<Name>(copy).tags = source_name.tags;
    storage_.get<Transform>(copy) = *from.TryGet<Transform>(source);
    for (const auto& [type_name, type] : components_.types().components()) {
      if (type == components_.types().Find<Name>() ||
          type == components_.types().Find<Transform>()) {
        continue;
      }
      const void* const component = from.TryGetRaw(source, *type);
      if (!component) continue;
      const StructInfo::Object value = type->clone(component);
      VisitEntityRefs(*type, value.get(), [&](EntityId& reference) {
        const auto it = new_ids.find(reference);
        if (it != new_ids.end()) reference = it->second;
      });
      type->move_assign(components_.Access(*type).add(storage_, copy),
                        value.get());
    }
    if (!from.Unknown(source).empty()) SetUnknown(copy, from.Unknown(source));
    storage_.emplace<PrefabMember>(
        copy, PrefabMember{.root = root, .source = from.Id(source)});
  }
  storage_.emplace<PrefabInstance>(
      root, PrefabInstance{.asset = asset, .prefab = std::move(prefab)});
  return root;
}

Entity Scene::FindMember(Entity instance_root, EntityId source) const {
  const PrefabMember* const root = TryGetMember(instance_root);
  if (root && root->source == source) return instance_root;
  const auto it = ids_.find(EntityId::Derive(Id(instance_root), source));
  if (it == ids_.end()) return kNullEntity;
  // An unrelated entity could have this ID, if a file says so.
  const PrefabMember* const member = TryGetMember(it->second);
  return member && member->root == instance_root ? it->second : kNullEntity;
}

void Scene::UnpackInstance(Entity instance_root) {
  MO_CHECK(TryGetInstance(instance_root), "not the root of an instance");
  std::vector<Entity> remaining = {instance_root};
  while (!remaining.empty()) {
    const Entity entity = remaining.back();
    remaining.pop_back();
    const PrefabMember* const member = TryGetMember(entity);
    if (member && member->root == instance_root) {
      storage_.remove<PrefabMember>(entity);
    }
    const std::vector<Entity>& children = NodeOf(entity).children;
    remaining.insert(remaining.end(), children.begin(), children.end());
  }
  for (const Entity child : Children(instance_root)) {
    storage_.remove<MissingParent>(child);
  }
  storage_.remove<PrefabInstance>(instance_root);
}

bool UsesPrefab(const Scene& scene, Entity root, const AssetId& prefab) {
  std::vector<Entity> remaining = {root};
  while (!remaining.empty()) {
    const Entity entity = remaining.back();
    remaining.pop_back();
    if (const PrefabInstance* const instance = scene.TryGetInstance(entity)) {
      if (instance->asset.id == prefab) return true;
      if (instance->prefab && UsesPrefab(*instance->prefab->scene, prefab)) {
        return true;
      }
    }
    const std::span<const Entity> children = scene.Children(entity);
    remaining.insert(remaining.end(), children.begin(), children.end());
  }
  return false;
}

bool UsesPrefab(const Scene& scene, const AssetId& prefab) {
  const std::span<const Entity> roots = scene.Roots();
  return std::any_of(roots.begin(), roots.end(), [&](Entity root) {
    return UsesPrefab(scene, root, prefab);
  });
}

StatusOr<std::shared_ptr<const Prefab>> PrefabLibrary::Load(
    const AssetRef& asset) {
  if (const auto it = loaded_.find(asset.id); it != loaded_.end()) {
    return it->second;
  }
  if (std::find(loading_.begin(), loading_.end(), asset.id) != loading_.end()) {
    return Status(StatusCode::kFailedPrecondition,
                  "the prefab contains itself");
  }
  if (loading_.size() >= size_t{kMaxPrefabDepth}) {
    return Status(StatusCode::kResourceExhausted,
                  "prefabs are nested deeper than " +
                      std::to_string(kMaxPrefabDepth) + " levels");
  }
  loading_.push_back(asset.id);
  const auto load = [&]() -> StatusOr<Prefab> {
    MO_ASSIGN_OR_RETURN(const std::string text, reader_(asset));
    return ParsePrefab(components_, text, this);
  };
  StatusOr<Prefab> prefab = load();
  loading_.pop_back();
  if (!prefab.ok()) return prefab.status();
  // Nested prefabs that were loaded before are not in `loading_`.
  if (prefab->depth > kMaxPrefabDepth) {
    return Status(StatusCode::kResourceExhausted,
                  "prefabs are nested deeper than " +
                      std::to_string(kMaxPrefabDepth) + " levels");
  }
  auto shared = std::make_shared<const Prefab>(*std::move(prefab));
  loaded_.emplace(asset.id, shared);
  return shared;
}

StatusOr<Json> FieldsInPrefab(const Scene& scene, Entity entity,
                              const StructInfo& type) {
  const PrefabMember* const member = scene.TryGetMember(entity);
  const Prefab* const prefab =
      member ? scene.TryGetInstance(member->root)->prefab.get() : nullptr;
  if (!prefab) {
    return Status(StatusCode::kNotFound, "the entity has no prefab");
  }
  MO_ASSIGN_OR_RETURN(const Entity source,
                      prefab->scene->FindById(member->source));
  const void* const component = prefab->scene->TryGetRaw(source, type);
  if (!component) {
    return Status(StatusCode::kNotFound,
                  "the prefab has no " + type.name + " here");
  }
  const StructInfo::Object expected = type.clone(component);
  const EntityId root = scene.Id(member->root);
  VisitEntityRefs(type, expected.get(), [&](EntityId& reference) {
    const StatusOr<Entity> target = prefab->scene->FindById(reference);
    if (!target.ok()) return;
    reference =
        *target == prefab->root ? root : EntityId::Derive(root, reference);
  });
  return GetFields(type, expected.get(), FieldSelection::kAll);
}

}  // namespace moengine
