#include "scene_edits.h"

#include "moengine/reflect/type_registry.h"
#include "moengine/scene/components.h"

namespace moengine {

EntityChanged Changed(const EditorSession& session, Entity entity) {
  return {.entity = session.scene().Id(entity),
          .revision = session.editor().Revision(entity)};
}

size_t SiblingIndexOf(const std::optional<int>& index) {
  return index ? static_cast<size_t>(*index) : Scene::kLast;
}

StatusOr<Entity> FindParent(const Scene& scene, const EntityId& id) {
  if (id.is_nil()) return kNullEntity;
  return scene.FindById(id);
}

StatusOr<const StructInfo*> FindComponentType(const EditorSession& session,
                                              std::string_view name) {
  const TypeRegistry& types = session.components().types();
  MO_ASSIGN_OR_RETURN(const StructInfo* const type, types.FindComponent(name));
  if (type == types.Find<Name>()) {
    return Status(StatusCode::kInvalidArgument,
                  "use entity.update to change the name and tags");
  }
  return type;
}

Status PutComponents(EditorSession& session, Entity entity,
                     const Json& components) {
  for (const auto& [name, fields] : components.items()) {
    MO_ASSIGN_OR_RETURN(const StructInfo* const type,
                        FindComponentType(session, name));
    Json complete = fields;
    MO_RETURN_IF_ERROR(session.CompleteAssets(*type, complete));
    MO_RETURN_IF_ERROR(
        session.scene().HasComponent(entity, *type)
            ? session.editor().SetComponent(entity, *type, complete)
            : session.editor().AddComponent(entity, *type, complete));
  }
  return OkStatus();
}

}  // namespace moengine
