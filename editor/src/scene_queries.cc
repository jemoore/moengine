#include "scene_queries.h"

#include <algorithm>

#include "moengine/reflect/fields.h"
#include "moengine/scene/components.h"

namespace moengine {
namespace {

std::vector<std::string> ComponentNames(const Scene& scene, Entity entity) {
  std::vector<std::string> names;
  const TypeRegistry& types = scene.components().types();
  for (const auto& [name, type] : types.components()) {
    if (type != types.Find<Name>() && scene.HasComponent(entity, *type)) {
      names.push_back(name);
    }
  }
  return names;
}

std::string LowerCase(std::string text) {
  // Only ASCII. Other letters have to match exactly.
  for (char& c : text) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return text;
}

}  // namespace

void EntityPage::Add(Entity entity, int depth) {
  const int index = list_.total++;
  if (index < offset_) return;
  if (index - offset_ >= limit_) {
    list_.next_offset = offset_ + limit_;
    return;
  }
  const Name& name = *scene_.TryGet<Name>(entity);
  const Entity parent = scene_.Parent(entity);
  list_.entities.push_back(
      {.entity = scene_.Id(entity),
       .name = name.name,
       .parent = parent == kNullEntity ? EntityId() : scene_.Id(parent),
       .depth = depth,
       .child_count = static_cast<int>(scene_.Children(entity).size()),
       .tags = name.tags,
       .components = ComponentNames(scene_, entity)});
}

StatusOr<EntityList> QueryEntities(const Scene& scene,
                                   const QueryRequest& request) {
  const StructInfo* type = nullptr;
  if (!request.component.empty()) {
    MO_ASSIGN_OR_RETURN(
        type, scene.components().types().FindComponent(request.component));
  }
  const std::string text = LowerCase(request.name);
  EntityPage page(scene, request.offset, request.limit);
  VisitTree(scene, kNullEntity, std::nullopt, [&](Entity entity, int depth) {
    const Name& name = *scene.TryGet<Name>(entity);
    if (type && !scene.HasComponent(entity, *type)) return;
    if (!request.tag.empty() && std::find(name.tags.begin(), name.tags.end(),
                                          request.tag) == name.tags.end()) {
      return;
    }
    if (LowerCase(name.name).find(text) == std::string::npos) return;
    page.Add(entity, depth);
  });
  return page.Take();
}

StatusOr<EntityDetails> DescribeEntity(const Scene& scene, Entity entity) {
  const Name& name = *scene.TryGet<Name>(entity);
  EntityDetails details;
  details.entity = scene.Id(entity);
  details.name = name.name;
  details.tags = name.tags;
  if (const Entity parent = scene.Parent(entity); parent != kNullEntity) {
    details.parent = scene.Id(parent);
  }
  for (const Entity child : scene.Children(entity)) {
    details.children.push_back(scene.Id(child));
  }
  const TypeRegistry& types = scene.components().types();
  for (const std::string& type_name : ComponentNames(scene, entity)) {
    MO_ASSIGN_OR_RETURN(const StructInfo* const type,
                        types.FindComponent(type_name));
    MO_ASSIGN_OR_RETURN(details.components[type_name],
                        scene.GetComponent(entity, *type));
  }
  for (const auto& [type_name, component] : scene.Unknown(entity)) {
    details.unknown_components.push_back(type_name);
  }
  details.rotation_degrees =
      EulerDegreesFromQuat(scene.TryGet<Transform>(entity)->rotation);
  details.world_position = Vec3(scene.WorldMatrix(entity)[3]);
  if (const PrefabInstance* const instance = scene.TryGetInstance(entity)) {
    details.prefab = instance->asset;
  } else {
    details.is_prefab_part = scene.TryGetMember(entity) != nullptr;
  }
  return details;
}

}  // namespace moengine
