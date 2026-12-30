// What several commands need to edit entities.

#ifndef MOENGINE_EDITOR_SRC_SCENE_EDITS_H_
#define MOENGINE_EDITOR_SRC_SCENE_EDITS_H_

#include <cstddef>
#include <optional>
#include <string_view>

#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/editor/editor_session.h"
#include "moengine/reflect/references.h"
#include "moengine/reflect/type_info.h"
#include "moengine/scene/entity.h"
#include "moengine/scene/scene.h"

namespace moengine {

// Usual result of an edit. Registered by RegisterSceneCommands.
struct EntityChanged {
  EntityId entity;
  int revision = 0;
};

EntityChanged Changed(const EditorSession& session, Entity entity);

// kNullEntity for a nil ID.
StatusOr<Entity> FindParent(const Scene& scene, const EntityId& id);

// Scene::kLast for none.
size_t SiblingIndexOf(const std::optional<int>& index);

// Not Name, which has commands of its own.
StatusOr<const StructInfo*> FindComponentType(const EditorSession& session,
                                              std::string_view name);

// Sets fields of components, given as {"Camera": {"far": 100}}. Adds those that
// the entity lacks.
Status PutComponents(EditorSession& session, Entity entity,
                     const Json& components);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_SCENE_EDITS_H_
