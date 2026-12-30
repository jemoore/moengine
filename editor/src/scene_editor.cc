#include "moengine/editor/scene_editor.h"

#include <memory>
#include <ranges>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "moengine/core/check.h"
#include "moengine/reflect/fields.h"
#include "moengine/scene/components.h"
#include "moengine/scene/entity_snapshot.h"
#include "moengine/scene/prefab.h"

namespace moengine {
namespace {

using NewIds = std::unordered_map<EntityId, EntityId>;

// Changes the references of a component to entities that have new IDs. Returns
// whether there were any.
bool MoveReferences(const StructInfo& type, void* component,
                    const NewIds& new_ids) {
  bool is_changed = false;
  VisitEntityRefs(type, component, [&](EntityId& reference) {
    const auto it = new_ids.find(reference);
    if (it == new_ids.end() || it->second == reference) return;
    reference = it->second;
    is_changed = true;
  });
  return is_changed;
}

}  // namespace

StatusOr<Entity> SceneEditor::Create(std::string_view name, Entity parent,
                                     size_t index, EntityId id) {
  MO_ASSIGN_OR_RETURN(const Entity entity,
                      scene_->CreateWithId(
                          id.is_nil() ? EntityId::Random() : id, name, parent));
  const Status status =
      scene_->SetParent(entity, parent, Scene::Keep::kLocal, index);
  MO_CHECK(status.ok(), "a new entity can be moved");
  NoteEntity(entity, /*is_added=*/true);
  return entity;
}

StatusOr<Entity> SceneEditor::Duplicate(Entity entity) {
  MO_ASSIGN_OR_RETURN(const Entity copy,
                      scene_->Restore(scene_->Capture(entity).WithNewIds(),
                                      scene_->Parent(entity),
                                      scene_->SiblingIndex(entity) + 1));
  NoteEntity(copy, /*is_added=*/true);
  return copy;
}

void SceneEditor::Destroy(Entity entity) {
  NoteEntity(entity, /*is_added=*/false);
  scene_->Destroy(entity);
}

StatusOr<Entity> SceneEditor::Instantiate(std::shared_ptr<const Prefab> prefab,
                                          const AssetRef& asset,
                                          std::string_view name, Entity parent,
                                          size_t index, EntityId id) {
  MO_ASSIGN_OR_RETURN(
      const Entity root,
      scene_->Instantiate(std::move(prefab), asset,
                          id.is_nil() ? EntityId::Random() : id, name, parent));
  const Status status =
      scene_->SetParent(root, parent, Scene::Keep::kLocal, index);
  MO_CHECK(status.ok(), "a new entity can be moved");
  NoteEntity(root, /*is_added=*/true);
  return root;
}

void SceneEditor::Unpack(Entity instance_root) {
  // Undone by removing and adding, as in SetParent.
  NoteEntity(instance_root, /*is_added=*/false);
  scene_->UnpackInstance(instance_root);
  NoteEntity(instance_root, /*is_added=*/true);
}

StatusOr<Entity> SceneEditor::ReplaceByInstance(
    Entity entity, std::shared_ptr<const Prefab> prefab, const AssetRef& asset,
    const std::unordered_map<EntityId, EntityId>& sources) {
  const EntityId root_id = scene_->Id(entity);
  const Entity parent = scene_->Parent(entity);
  const size_t index = scene_->SiblingIndex(entity);
  const std::string name = scene_->TryGet<Name>(entity)->name;

  NewIds new_ids;
  for (const auto& [old_id, source] : sources) {
    new_ids.emplace(old_id, old_id == root_id
                                ? root_id
                                : EntityId::Derive(root_id, source));
  }
  // What the prefab may not have, such as where the entity is.
  Scene originals(scene_->components());
  MO_RETURN_IF_ERROR(
      originals.Restore(scene_->Capture(entity), kNullEntity).status());

  Destroy(entity);
  MO_ASSIGN_OR_RETURN(
      const Entity root,
      scene_->Instantiate(std::move(prefab), asset, root_id, name, parent));
  const Status moved =
      scene_->SetParent(root, parent, Scene::Keep::kLocal, index);
  MO_CHECK(moved.ok(), "a new entity can be moved");
  for (const auto& [old_id, new_id] : new_ids) {
    const StatusOr<Entity> original = originals.FindById(old_id);
    const StatusOr<Entity> copy = scene_->FindById(new_id);
    MO_CHECK(original.ok(), "`sources` has an entity that does not exist");
    if (!copy.ok()) {
      return Status(StatusCode::kInternal, "the prefab lacks an entity");
    }
    for (const StructInfo* const type : Components()) {
      const void* const component = originals.TryGetRaw(*original, *type);
      if (!component) {
        if (scene_->TryGetRaw(*copy, *type)) {
          scene_->PutComponent(*copy, *type, nullptr);
        }
        continue;
      }
      scene_->PutComponent(*copy, *type, component);
    }
  }
  NoteEntity(root, /*is_added=*/true);

  // Also in the instance itself.
  for (const Entity other : scene_->InOrder()) {
    for (const StructInfo* const type : Components()) {
      const void* const component = scene_->TryGetRaw(other, *type);
      if (!component) continue;
      const StructInfo::Object value = type->clone(component);
      if (!MoveReferences(*type, value.get(), new_ids)) continue;
      std::shared_ptr<const void> before = Copy(other, *type);
      scene_->PutComponent(other, *type, value.get());
      NoteComponent(other, *type, std::move(before));
    }
  }
  return root;
}

std::vector<const StructInfo*> SceneEditor::Components() const {
  std::vector<const StructInfo*> result;
  for (const auto& [name, type] : scene_->components().types().components()) {
    result.push_back(type);
  }
  return result;
}

Status SceneEditor::ReplaceUsers(const AssetId& prefab, const Scene& updated) {
  const std::span<const Entity> roots = scene_->Roots();
  for (const Entity root : std::vector<Entity>(roots.begin(), roots.end())) {
    if (!UsesPrefab(*scene_, root, prefab)) continue;
    MO_ASSIGN_OR_RETURN(const Entity source,
                        updated.FindById(scene_->Id(root)));
    const size_t index = scene_->SiblingIndex(root);
    Destroy(root);
    MO_ASSIGN_OR_RETURN(
        const Entity replaced,
        scene_->Restore(updated.Capture(source), kNullEntity, index));
    NoteEntity(replaced, /*is_added=*/true);
  }
  return OkStatus();
}

Status SceneEditor::SetParent(Entity entity, Entity parent, Scene::Keep keep,
                              size_t index) {
  // Undone by removing and adding, which restores what SetParent forgets.
  SceneEdits::EntityChange removed = {
      .entities =
          std::make_shared<const EntitySnapshot>(scene_->Capture(entity)),
      .parent = scene_->Parent(entity) == kNullEntity
                    ? EntityId()
                    : scene_->Id(scene_->Parent(entity)),
      .index = scene_->SiblingIndex(entity)};
  MO_RETURN_IF_ERROR(scene_->SetParent(entity, parent, keep, index));
  edits_.changes_.emplace_back(std::move(removed));
  NoteEntity(entity, /*is_added=*/true);
  return OkStatus();
}

Status SceneEditor::AddComponent(Entity entity, const StructInfo& type,
                                 const Json& fields) {
  MO_RETURN_IF_ERROR(scene_->AddComponent(entity, type, fields));
  NoteComponent(entity, type, nullptr);
  return OkStatus();
}

Status SceneEditor::SetComponent(Entity entity, const StructInfo& type,
                                 const Json& fields) {
  std::shared_ptr<const void> before = Copy(entity, type);
  MO_RETURN_IF_ERROR(scene_->SetComponent(entity, type, fields));
  NoteComponent(entity, type, std::move(before));
  return OkStatus();
}

Status SceneEditor::RemoveComponent(Entity entity, const StructInfo& type) {
  std::shared_ptr<const void> before = Copy(entity, type);
  MO_RETURN_IF_ERROR(scene_->RemoveComponent(entity, type));
  NoteComponent(entity, type, std::move(before));
  return OkStatus();
}

std::shared_ptr<const void> SceneEditor::Copy(Entity entity,
                                              const StructInfo& type) const {
  const void* const component = scene_->TryGetRaw(entity, type);
  if (!component) return nullptr;
  return type.clone(component);
}

void SceneEditor::NoteComponent(Entity entity, const StructInfo& type,
                                std::shared_ptr<const void> before) {
  const EntityId id = scene_->Id(entity);
  edits_.changes_.emplace_back(
      SceneEdits::ComponentChange{.entity = id,
                                  .type = &type,
                                  .before = std::move(before),
                                  .after = Copy(entity, type)});
  Touch(id);
}

void SceneEditor::NoteEntity(Entity entity, bool is_added) {
  const Entity parent = scene_->Parent(entity);
  edits_.changes_.emplace_back(SceneEdits::EntityChange{
      .entities =
          std::make_shared<const EntitySnapshot>(scene_->Capture(entity)),
      .parent = parent == kNullEntity ? EntityId() : scene_->Id(parent),
      .index = scene_->SiblingIndex(entity),
      .is_added = is_added});
  TouchAll(entity);
}

void SceneEditor::Touch(const EntityId& entity) {
  revisions_[entity] = ++last_revision_;
}

void SceneEditor::TouchAll(Entity entity) {
  ++last_revision_;
  std::vector<Entity> remaining = {entity};
  while (!remaining.empty()) {
    const Entity next = remaining.back();
    remaining.pop_back();
    revisions_[scene_->Id(next)] = last_revision_;
    const std::span<const Entity> children = scene_->Children(next);
    remaining.insert(remaining.end(), children.begin(), children.end());
  }
}

int SceneEditor::Revision(Entity entity) const {
  const auto it = revisions_.find(scene_->Id(entity));
  return it == revisions_.end() ? 0 : it->second;
}

void SceneEditor::Undo(const SceneEdits& edits) {
  MO_CHECK(edits_.empty(), "take the edits first");
  for (const auto& change : edits.changes_ | std::views::reverse) {
    std::visit([&](const auto& c) { Apply(c, /*forward=*/false); }, change);
  }
}

void SceneEditor::Redo(const SceneEdits& edits) {
  MO_CHECK(edits_.empty(), "take the edits first");
  for (const auto& change : edits.changes_) {
    std::visit([&](const auto& c) { Apply(c, /*forward=*/true); }, change);
  }
}

void SceneEditor::Apply(const SceneEdits::ComponentChange& change,
                        bool forward) {
  const StatusOr<Entity> entity = scene_->FindById(change.entity);
  MO_CHECK(entity.ok(), "edits are undone in the wrong order");
  scene_->PutComponent(*entity, *change.type,
                       (forward ? change.after : change.before).get());
  Touch(change.entity);
}

void SceneEditor::Apply(const SceneEdits::EntityChange& change, bool forward) {
  if (change.is_added != forward) {
    const StatusOr<Entity> entity =
        scene_->FindById(change.entities->root_id());
    MO_CHECK(entity.ok(), "edits are undone in the wrong order");
    scene_->Destroy(*entity);
    return;
  }
  Entity parent = kNullEntity;
  if (!change.parent.is_nil()) {
    const StatusOr<Entity> found = scene_->FindById(change.parent);
    MO_CHECK(found.ok(), "edits are undone in the wrong order");
    parent = *found;
  }
  const StatusOr<Entity> entity =
      scene_->Restore(*change.entities, parent, change.index);
  MO_CHECK(entity.ok(), "edits are undone in the wrong order");
  TouchAll(*entity);
}

}  // namespace moengine
