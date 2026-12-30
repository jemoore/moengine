#include "moengine/scene/entity_snapshot.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "moengine/core/check.h"
#include "moengine/reflect/fields.h"

namespace moengine {

EntitySnapshot EntitySnapshot::WithNewIds() const {
  std::unordered_map<EntityId, EntityId> new_ids;
  for (const Item& item : items_) {
    // Parts of an instance are found by an ID that is derived from its root,
    // which comes first.
    const auto root = !item.member.root.is_nil() && item.member.root != item.id
                          ? new_ids.find(item.member.root)
                          : new_ids.end();
    new_ids.emplace(item.id,
                    root == new_ids.end()
                        ? EntityId::Random()
                        : EntityId::Derive(root->second, item.member.source));
  }
  EntitySnapshot copy;
  copy.items_.reserve(items_.size());
  for (const Item& item : items_) {
    Item to = {.id = new_ids.at(item.id),
               .parent = item.parent,
               .unknown = item.unknown,
               .missing_parent = item.missing_parent};
    if (item.instance) {
      to.instance = std::make_unique<const PrefabInstance>(*item.instance);
    }
    if (new_ids.contains(item.member.root)) {
      to.member = {.root = new_ids.at(item.member.root),
                   .source = item.member.source};
    }
    for (const auto& [type, component] : item.components) {
      StructInfo::Object value = type->clone(component.get());
      VisitEntityRefs(*type, value.get(), [&](EntityId& reference) {
        const auto it = new_ids.find(reference);
        if (it != new_ids.end()) reference = it->second;
      });
      to.components.emplace_back(type, std::move(value));
    }
    copy.items_.push_back(std::move(to));
  }
  return copy;
}

EntitySnapshot Scene::Capture(Entity entity) const {
  CheckAlive(entity);
  EntitySnapshot snapshot;
  std::vector<std::pair<Entity, size_t>> remaining = {{entity, 0}};
  while (!remaining.empty()) {
    const auto [next, parent] = remaining.back();
    remaining.pop_back();
    const size_t index = snapshot.items_.size();
    EntitySnapshot::Item item = {
        .id = Id(next), .parent = parent, .unknown = Unknown(next)};
    for (const auto& [name, type] : components_.types().components()) {
      if (const void* const component = TryGetRaw(next, *type)) {
        item.components.emplace_back(type, type->clone(component));
      }
    }
    if (const PrefabInstance* const instance = TryGetInstance(next)) {
      item.instance = std::make_unique<const PrefabInstance>(*instance);
    }
    if (const PrefabMember* const member = TryGetMember(next)) {
      item.member = EntitySnapshot::Member{.root = Id(member->root),
                                           .source = member->source};
    }
    if (const auto* const missing = storage_.try_get<MissingParent>(next)) {
      item.missing_parent = missing->source;
    }
    snapshot.items_.push_back(std::move(item));
    const std::vector<Entity>& children = NodeOf(next).children;
    for (auto it = children.rbegin(); it != children.rend(); ++it) {
      remaining.emplace_back(*it, index);
    }
  }
  return snapshot;
}

StatusOr<Entity> Scene::Restore(const EntitySnapshot& snapshot, Entity parent,
                                size_t index) {
  if (parent != kNullEntity) CheckAlive(parent);
  if (snapshot.size() > kMaxEntitiesWithPrefabs ||
      size() > kMaxEntitiesWithPrefabs - snapshot.size()) {
    return Status(StatusCode::kResourceExhausted,
                  "too many entities; the limit is " +
                      std::to_string(kMaxEntitiesWithPrefabs));
  }
  for (const EntitySnapshot::Item& item : snapshot.items_) {
    if (ids_.contains(item.id)) {
      return Status(StatusCode::kAlreadyExists,
                    "entity ID " + item.id.ToString() + " is already in use");
    }
  }
  std::vector<Entity> entities;
  entities.reserve(snapshot.size());
  for (const EntitySnapshot::Item& item : snapshot.items_) {
    const StatusOr<Entity> created = CreateWithId(
        item.id, "", entities.empty() ? parent : entities[item.parent]);
    MO_CHECK(created.ok(), "IDs were checked before");
    const Entity entity = *created;
    entities.push_back(entity);
    for (const auto& [type, component] : item.components) {
      PutComponent(entity, *type, component.get());
    }
    if (!item.unknown.empty()) SetUnknown(entity, item.unknown);
    if (item.instance) storage_.emplace<PrefabInstance>(entity, *item.instance);
    if (!item.member.root.is_nil()) {
      // The instance may not be part of the snapshot.
      const auto root = ids_.find(item.member.root);
      if (root != ids_.end()) {
        storage_.emplace<PrefabMember>(
            entity,
            PrefabMember{.root = root->second, .source = item.member.source});
      }
    }
    if (!item.missing_parent.is_nil()) {
      storage_.emplace<MissingParent>(entity,
                                      MissingParent{item.missing_parent});
    }
  }
  MoveToIndex(entities.front(), index);
  return entities.front();
}

void Scene::PutComponent(Entity entity, const StructInfo& type,
                         const void* value) {
  const internal::ComponentAccess& access = components_.Access(type);
  CheckAlive(entity);
  if (!value) {
    CheckNotIterating();
    MO_CHECK(&type != components_.types().Find<Name>() &&
                 &type != components_.types().Find<Transform>(),
             "every entity needs these");
    access.remove(storage_, entity);
    ++version_;
    return;
  }
  void* to = const_cast<void*>(access.try_get(storage_, entity));
  if (!to) to = access.add(storage_, entity);
  type.move_assign(to, type.clone(value).get());
  ++version_;
  if (&type == components_.types().Find<Transform>()) MarkWorldOutdated(entity);
}

size_t Scene::SiblingIndex(Entity entity) const {
  const Entity parent = Parent(entity);
  const std::vector<Entity>& siblings =
      parent == kNullEntity ? roots_ : NodeOf(parent).children;
  return static_cast<size_t>(
      std::find(siblings.begin(), siblings.end(), entity) - siblings.begin());
}

void Scene::MoveToIndex(Entity entity, size_t index) {
  std::vector<Entity>& siblings = ChildList(Parent(entity));
  std::erase(siblings, entity);
  index = std::min(index, siblings.size());
  siblings.insert(siblings.begin() + static_cast<std::ptrdiff_t>(index),
                  entity);
}

}  // namespace moengine
