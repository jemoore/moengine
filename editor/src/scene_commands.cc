#include "moengine/editor/scene_commands.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "moengine/core/json.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/editor/editor_session.h"
#include "moengine/reflect/fields.h"
#include "moengine/reflect/references.h"
#include "moengine/scene/components.h"
#include "moengine/scene/scene.h"
#include "scene_edits.h"
#include "scene_queries.h"

namespace moengine {
namespace {

// ---- Helpers ------------------------------------------------------------

Status CheckRevision(const EditorSession& session, Entity entity,
                     const std::optional<int>& expected) {
  const int revision = session.editor().Revision(entity);
  if (!expected || *expected == revision) return OkStatus();
  return Status(StatusCode::kFailedPrecondition,
                "the entity was changed in the meantime; its revision is " +
                    std::to_string(revision) + ", not " +
                    std::to_string(*expected));
}

Status SetName(EditorSession& session, Entity entity,
               const std::optional<std::string>& name,
               const std::optional<std::vector<std::string>>& tags) {
  Json fields = Json::object();
  if (name) fields["name"] = *name;
  if (tags) fields["tags"] = *tags;
  if (fields.empty()) return OkStatus();
  return session.editor().SetComponent(
      entity, *session.components().types().Find<Name>(), fields);
}

// ---- Scenes -------------------------------------------------------------

struct SceneCreateRequest {
  std::string path;
  bool discard_changes = false;
};
struct SceneOpenRequest {
  std::string path;
  bool discard_changes = false;
};
struct SceneOpened {
  std::string path;
  int entity_count = 0;
  std::vector<std::string> warnings;
};
struct SceneSaveRequest {
  std::string path;
  bool overwrite = false;
};
struct SceneSaved {
  std::string path;
};
struct SceneCopy {
  std::string copy;
  std::string scene;
  std::string time;
};
struct SceneState {
  std::string path;
  bool is_modified = false;
  int entity_count = 0;
  std::vector<SceneCopy> recovery_copies;
};
struct SceneRestoreRequest {
  std::string copy;
  bool discard_changes = false;
};
struct SceneDeleteCopyRequest {
  std::string copy;
};
struct SceneCopyDeleted {
  std::string copy;
};

Status CheckDiscard(const EditorSession& session, bool discard_changes) {
  if (discard_changes || !session.is_modified()) return OkStatus();
  return Status(StatusCode::kFailedPrecondition,
                "the open scene has changes that are not saved; use scene.save "
                "first, or set discard_changes");
}

SceneState StateOf(const EditorSession& session) {
  SceneState state = {.path = session.scene_path(),
                      .is_modified = session.is_modified(),
                      .entity_count = static_cast<int>(session.scene().size()),
                      .recovery_copies = {}};
  const StatusOr<std::vector<RecoveryCopy>> copies =
      session.ListRecoveryCopies();
  // The rest is still true.
  if (!copies.ok()) return state;
  state.recovery_copies.reserve(copies->size());
  for (const RecoveryCopy& copy : *copies) {
    state.recovery_copies.push_back({.copy = copy.id.ToString(),
                                     .scene = copy.scene,
                                     .time = FormatRecoveryTime(copy.time)});
  }
  return state;
}

StatusOr<SceneState> CreateScene(EditorSession& session,
                                 const SceneCreateRequest& request) {
  MO_RETURN_IF_ERROR(CheckDiscard(session, request.discard_changes));
  MO_RETURN_IF_ERROR(session.CreateScene(request.path));
  return StateOf(session);
}

StatusOr<SceneOpened> OpenScene(EditorSession& session,
                                const SceneOpenRequest& request) {
  MO_RETURN_IF_ERROR(CheckDiscard(session, request.discard_changes));
  MO_ASSIGN_OR_RETURN(std::vector<std::string> warnings,
                      session.OpenScene(request.path));
  return SceneOpened{.path = session.scene_path(),
                     .entity_count = static_cast<int>(session.scene().size()),
                     .warnings = std::move(warnings)};
}

StatusOr<SceneOpened> RestoreScene(EditorSession& session,
                                   const SceneRestoreRequest& request) {
  MO_RETURN_IF_ERROR(CheckDiscard(session, request.discard_changes));
  MO_ASSIGN_OR_RETURN(const Uuid id, Uuid::Parse(request.copy));
  MO_ASSIGN_OR_RETURN(std::vector<std::string> warnings,
                      session.RestoreRecoveryCopy(id));
  return SceneOpened{.path = session.scene_path(),
                     .entity_count = static_cast<int>(session.scene().size()),
                     .warnings = std::move(warnings)};
}

StatusOr<SceneCopyDeleted> DeleteSceneCopy(
    EditorSession& session, const SceneDeleteCopyRequest& request) {
  MO_ASSIGN_OR_RETURN(const Uuid id, Uuid::Parse(request.copy));
  MO_RETURN_IF_ERROR(session.DeleteRecoveryCopy(id));
  return SceneCopyDeleted{.copy = id.ToString()};
}

StatusOr<SceneSaved> SaveScene(EditorSession& session,
                               const SceneSaveRequest& request) {
  MO_RETURN_IF_ERROR(session.SaveScene(request.path, request.overwrite));
  return SceneSaved{.path = session.scene_path()};
}

struct TreeRequest {
  EntityId root;
  std::optional<int> max_depth;
  int offset = 0;
  int limit = 200;
};
StatusOr<EntityList> ListTree(const EditorSession& session,
                              const TreeRequest& request) {
  const Scene& scene = session.scene();
  MO_ASSIGN_OR_RETURN(const Entity root, FindParent(scene, request.root));
  EntityPage page(scene, request.offset, request.limit);
  VisitTree(scene, root, request.max_depth,
            [&](Entity entity, int depth) { page.Add(entity, depth); });
  return page.Take();
}

// ---- Entities -----------------------------------------------------------

struct EntityRequest {
  EntityId entity;
};
struct EntityCreateRequest {
  std::string name = "Entity";
  EntityId parent;
  std::optional<int> index;
  EntityId id;
  std::vector<std::string> tags;
  Json components = Json::object();
};
struct EntityUpdateRequest {
  EntityId entity;
  std::optional<std::string> name;
  std::optional<std::vector<std::string>> tags;
  Json components = Json::object();
  std::vector<std::string> remove_components;
  std::optional<int> expected_revision;
};
struct EntityDuplicateRequest {
  EntityId entity;
  std::optional<std::string> name;
};
struct EntityDeleted {
  int count = 0;
};
struct EntityReparentRequest {
  EntityId entity;
  EntityId parent;
  std::optional<int> index;
  bool keep_world_transform = true;
};

StatusOr<EntityChanged> CreateEntity(EditorSession& session,
                                     const EntityCreateRequest& request) {
  MO_ASSIGN_OR_RETURN(const Entity parent,
                      FindParent(session.scene(), request.parent));
  MO_ASSIGN_OR_RETURN(
      const Entity entity,
      session.editor().Create(request.name, parent,
                              SiblingIndexOf(request.index), request.id));
  if (!request.tags.empty()) {
    MO_RETURN_IF_ERROR(SetName(session, entity, std::nullopt, request.tags));
  }
  MO_RETURN_IF_ERROR(PutComponents(session, entity, request.components));
  return Changed(session, entity);
}

StatusOr<EntityDetails> GetEntity(const EditorSession& session,
                                  const EntityRequest& request) {
  const Scene& scene = session.scene();
  MO_ASSIGN_OR_RETURN(const Entity entity, scene.FindById(request.entity));
  MO_ASSIGN_OR_RETURN(EntityDetails details, DescribeEntity(scene, entity));
  details.revision = session.editor().Revision(entity);
  return details;
}

StatusOr<EntityChanged> UpdateEntity(EditorSession& session,
                                     const EntityUpdateRequest& request) {
  MO_ASSIGN_OR_RETURN(const Entity entity,
                      session.scene().FindById(request.entity));
  MO_RETURN_IF_ERROR(CheckRevision(session, entity, request.expected_revision));
  MO_RETURN_IF_ERROR(SetName(session, entity, request.name, request.tags));
  for (const std::string& name : request.remove_components) {
    MO_ASSIGN_OR_RETURN(const StructInfo* const type,
                        FindComponentType(session, name));
    MO_RETURN_IF_ERROR(session.editor().RemoveComponent(entity, *type));
  }
  MO_RETURN_IF_ERROR(PutComponents(session, entity, request.components));
  return Changed(session, entity);
}

StatusOr<EntityChanged> DuplicateEntity(EditorSession& session,
                                        const EntityDuplicateRequest& request) {
  MO_ASSIGN_OR_RETURN(const Entity entity,
                      session.scene().FindById(request.entity));
  MO_ASSIGN_OR_RETURN(const Entity copy, session.editor().Duplicate(entity));
  MO_RETURN_IF_ERROR(SetName(session, copy, request.name, std::nullopt));
  return Changed(session, copy);
}

StatusOr<EntityDeleted> DeleteEntity(EditorSession& session,
                                     const EntityRequest& request) {
  MO_ASSIGN_OR_RETURN(const Entity entity,
                      session.scene().FindById(request.entity));
  const size_t before = session.scene().size();
  session.editor().Destroy(entity);
  return EntityDeleted{.count =
                           static_cast<int>(before - session.scene().size())};
}

StatusOr<EntityChanged> ReparentEntity(EditorSession& session,
                                       const EntityReparentRequest& request) {
  const Scene& scene = session.scene();
  MO_ASSIGN_OR_RETURN(const Entity entity, scene.FindById(request.entity));
  MO_ASSIGN_OR_RETURN(const Entity parent, FindParent(scene, request.parent));
  MO_RETURN_IF_ERROR(session.editor().SetParent(
      entity, parent,
      request.keep_world_transform ? Scene::Keep::kWorld : Scene::Keep::kLocal,
      SiblingIndexOf(request.index)));
  return Changed(session, entity);
}

// ---- Components ---------------------------------------------------------

struct ComponentRequest {
  EntityId entity;
  std::string component;
  Json fields = Json::object();
  std::optional<int> expected_revision;
};
struct ComponentRemoveRequest {
  EntityId entity;
  std::string component;
  std::optional<int> expected_revision;
};

struct Target {
  Entity entity = kNullEntity;
  const StructInfo* type = nullptr;
};

template <typename Request>
StatusOr<Target> FindTarget(const EditorSession& session,
                            const Request& request) {
  Target target;
  MO_ASSIGN_OR_RETURN(target.entity, session.scene().FindById(request.entity));
  MO_RETURN_IF_ERROR(
      CheckRevision(session, target.entity, request.expected_revision));
  MO_ASSIGN_OR_RETURN(target.type,
                      FindComponentType(session, request.component));
  return target;
}

StatusOr<EntityChanged> AddComponent(EditorSession& session,
                                     const ComponentRequest& request) {
  MO_ASSIGN_OR_RETURN(const Target target, FindTarget(session, request));
  Json fields = request.fields;
  MO_RETURN_IF_ERROR(session.CompleteAssets(*target.type, fields));
  MO_RETURN_IF_ERROR(
      session.editor().AddComponent(target.entity, *target.type, fields));
  return Changed(session, target.entity);
}

StatusOr<EntityChanged> SetComponent(EditorSession& session,
                                     const ComponentRequest& request) {
  MO_ASSIGN_OR_RETURN(const Target target, FindTarget(session, request));
  Json fields = request.fields;
  MO_RETURN_IF_ERROR(session.CompleteAssets(*target.type, fields));
  MO_RETURN_IF_ERROR(
      session.editor().SetComponent(target.entity, *target.type, fields));
  return Changed(session, target.entity);
}

StatusOr<EntityChanged> RemoveComponent(EditorSession& session,
                                        const ComponentRemoveRequest& request) {
  MO_ASSIGN_OR_RETURN(const Target target, FindTarget(session, request));
  MO_RETURN_IF_ERROR(
      session.editor().RemoveComponent(target.entity, *target.type));
  return Changed(session, target.entity);
}

// ---- Registration -------------------------------------------------------

constexpr const char* kFieldsDoc =
    "Values by field name. A rotation can be a quaternion [x, y, z, w], or "
    "angles in degrees [pitch, yaw, roll].";
constexpr const char* kComponentsDoc =
    "Fields by component name, such as {\"Transform\": {\"position\": [0, 1, "
    "0]}}. A rotation can be a quaternion [x, y, z, w], or angles in degrees "
    "[pitch, yaw, roll].";
constexpr const char* kRevisionDoc =
    "Fails if the entity has another revision, because someone else changed "
    "it.";
constexpr double kMaxIndex = 1e6;

void RegisterSceneFileCommands(CommandRegistry& registry) {
  TypeRegistry& types = registry.types();
  types.Struct<SceneCopy>("SceneCopy")
      .Field("copy", &SceneCopy::copy)
      .Doc("Its ID, for scene.restore and scene.delete_copy.")
      .Field("scene", &SceneCopy::scene)
      .Doc("Empty if the scene had no file yet.")
      .Field("time", &SceneCopy::time);
  types.Struct<SceneState>("SceneState")
      .Field("path", &SceneState::path)
      .Doc("Empty if the scene has no file yet.")
      .Field("is_modified", &SceneState::is_modified)
      .Field("entity_count", &SceneState::entity_count)
      .Field("recovery_copies", &SceneState::recovery_copies)
      .Doc(
          "Changes to any scene that were not saved when the editor ended "
          "unexpectedly.");
  types.Struct<SceneRestoreRequest>("SceneRestoreRequest")
      .Field("copy", &SceneRestoreRequest::copy)
      .Doc("An ID from \"recovery_copies\" of scene.state.")
      .Required()
      .Field("discard_changes", &SceneRestoreRequest::discard_changes)
      .Doc("Allows losing changes to the open scene.");
  types.Struct<SceneDeleteCopyRequest>("SceneDeleteCopyRequest")
      .Field("copy", &SceneDeleteCopyRequest::copy)
      .Doc("An ID from \"recovery_copies\" of scene.state.")
      .Required();
  types.Struct<SceneCopyDeleted>("SceneCopyDeleted")
      .Field("copy", &SceneCopyDeleted::copy);
  types.Struct<SceneCreateRequest>("SceneCreateRequest")
      .Field("path", &SceneCreateRequest::path)
      .Doc("Such as scenes/main.scene.json.")
      .Required()
      .Field("discard_changes", &SceneCreateRequest::discard_changes)
      .Doc("Allows losing changes to the open scene.");
  types.Struct<SceneOpenRequest>("SceneOpenRequest")
      .Field("path", &SceneOpenRequest::path)
      .Doc("Such as scenes/main.scene.json.")
      .Required()
      .Field("discard_changes", &SceneOpenRequest::discard_changes)
      .Doc("Allows losing changes to the open scene.");
  types.Struct<SceneOpened>("SceneOpened")
      .Field("path", &SceneOpened::path)
      .Field("entity_count", &SceneOpened::entity_count)
      .Field("warnings", &SceneOpened::warnings);
  types.Struct<SceneSaveRequest>("SceneSaveRequest")
      .Field("path", &SceneSaveRequest::path)
      .Doc(
          "Saves as another file, and continues with that. Empty for the same "
          "file.")
      .Field("overwrite", &SceneSaveRequest::overwrite)
      .Doc(
          "Replaces a file that exists already or was changed by another "
          "program.");
  types.Struct<SceneSaved>("SceneSaved").Field("path", &SceneSaved::path);

  registry.Add<NoParameters, SceneState>(
      "scene.state", CommandKind::kRead,
      "Tells which scene is open and whether it has changes that are not "
      "saved.",
      [](EditorSession& session, const NoParameters&) -> StatusOr<SceneState> {
        return StateOf(session);
      });
  registry.Add<SceneCreateRequest, SceneState>(
      "scene.create", CommandKind::kAction,
      "Creates an empty scene file and opens it. A scene needs a camera and "
      "usually a light to show anything.",
      CreateScene);
  registry.Add<SceneOpenRequest, SceneOpened>(
      "scene.open", CommandKind::kAction,
      "Opens a scene for editing. Clears the undo history.", OpenScene);
  registry.Add<SceneSaveRequest, SceneSaved>(
      "scene.save", CommandKind::kAction, "Saves the open scene.", SaveScene);
  registry.Add<SceneRestoreRequest, SceneOpened>(
      "scene.restore", CommandKind::kAction,
      "Opens a scene with the changes that were not saved when the editor "
      "ended unexpectedly. Use scene.save to keep them.",
      RestoreScene);
  registry.Add<SceneDeleteCopyRequest, SceneCopyDeleted>(
      "scene.delete_copy", CommandKind::kAction,
      "Deletes a recovery copy that is not needed. This cannot be undone.",
      DeleteSceneCopy);
}

void RegisterQueryCommands(CommandRegistry& registry) {
  TypeRegistry& types = registry.types();
  types.Struct<EntitySummary>("EntitySummary")
      .Field("entity", &EntitySummary::entity)
      .Field("name", &EntitySummary::name)
      .Field("parent", &EntitySummary::parent)
      .Field("depth", &EntitySummary::depth)
      .Field("child_count", &EntitySummary::child_count)
      .Field("tags", &EntitySummary::tags)
      .Field("components", &EntitySummary::components);
  types.Struct<EntityList>("EntityList")
      .Field("entities", &EntityList::entities)
      .Field("total", &EntityList::total)
      .Doc("How many there are on all pages.")
      .Field("next_offset", &EntityList::next_offset)
      .Doc("Where the next page starts, or null on the last one.");
  types.Struct<TreeRequest>("TreeRequest")
      .Field("root", &TreeRequest::root)
      .Doc("Only this entity and what is below it.")
      .Field("max_depth", &TreeRequest::max_depth)
      .Doc("0 for only the topmost entities.")
      .Range(0, kMaxIndex)
      .Field("offset", &TreeRequest::offset)
      .Range(0, kMaxIndex)
      .Field("limit", &TreeRequest::limit)
      .Range(1, 1000);
  types.Struct<QueryRequest>("QueryRequest")
      .Field("name", &QueryRequest::name)
      .Doc("Part of the name. Upper and lower case are the same.")
      .Field("tag", &QueryRequest::tag)
      .Field("component", &QueryRequest::component)
      .Doc("The type of a component, such as Camera.")
      .Field("offset", &QueryRequest::offset)
      .Range(0, kMaxIndex)
      .Field("limit", &QueryRequest::limit)
      .Range(1, 1000);
  registry.Add<TreeRequest, EntityList>(
      "scene.tree", CommandKind::kRead,
      "Lists the entities of the scene, parents before children.", ListTree);
  registry.Add<QueryRequest, EntityList>(
      "scene.query", CommandKind::kRead,
      "Finds entities that match all of the conditions given.",
      [](const EditorSession& session, const QueryRequest& request) {
        return QueryEntities(session.scene(), request);
      });
}

void RegisterEntityCommands(CommandRegistry& registry) {
  TypeRegistry& types = registry.types();
  types.Struct<EntityRequest>("EntityRequest")
      .Field("entity", &EntityRequest::entity)
      .Required();
  types.Struct<EntityChanged>("EntityChanged")
      .Field("entity", &EntityChanged::entity)
      .Field("revision", &EntityChanged::revision)
      .Doc("Changes whenever the entity does.");
  types.Struct<EntityCreateRequest>("EntityCreateRequest")
      .Field("name", &EntityCreateRequest::name)
      .Field("parent", &EntityCreateRequest::parent)
      .Doc("Null for an entity at the top.")
      .Field("index", &EntityCreateRequest::index)
      .Doc("The position among its siblings. The last one by default.")
      .Range(0, kMaxIndex)
      .Field("id", &EntityCreateRequest::id)
      .Doc("A new ID by default.")
      .Field("tags", &EntityCreateRequest::tags)
      .Field("components", &EntityCreateRequest::components)
      .Doc(kComponentsDoc);
  types.Struct<EntityDetails>("EntityDetails")
      .Field("entity", &EntityDetails::entity)
      .Field("name", &EntityDetails::name)
      .Field("tags", &EntityDetails::tags)
      .Field("parent", &EntityDetails::parent)
      .Field("children", &EntityDetails::children)
      .Field("components", &EntityDetails::components)
      .Field("unknown_components", &EntityDetails::unknown_components)
      .Doc("Kept in the file, but not known to this version of the engine.")
      .Field("rotation_degrees", &EntityDetails::rotation_degrees)
      .Doc("Transform.rotation as [pitch, yaw, roll].")
      .Field("world_position", &EntityDetails::world_position)
      .Field("prefab", &EntityDetails::prefab)
      .Doc("What this is an instance of, or null.")
      .Field("is_prefab_part", &EntityDetails::is_prefab_part)
      .Doc("Whether it came with an instance above it.")
      .Field("revision", &EntityDetails::revision);
  types.Struct<EntityUpdateRequest>("EntityUpdateRequest")
      .Field("entity", &EntityUpdateRequest::entity)
      .Required()
      .Field("name", &EntityUpdateRequest::name)
      .Field("tags", &EntityUpdateRequest::tags)
      .Doc("Replaces all tags.")
      .Field("components", &EntityUpdateRequest::components)
      .Doc(kComponentsDoc)
      .Field("remove_components", &EntityUpdateRequest::remove_components)
      .Field("expected_revision", &EntityUpdateRequest::expected_revision)
      .Doc(kRevisionDoc);
  types.Struct<EntityDuplicateRequest>("EntityDuplicateRequest")
      .Field("entity", &EntityDuplicateRequest::entity)
      .Required()
      .Field("name", &EntityDuplicateRequest::name)
      .Doc("Of the copy. The same by default.");
  types.Struct<EntityDeleted>("EntityDeleted")
      .Field("count", &EntityDeleted::count)
      .Doc("With the entities that were below it.");
  types.Struct<EntityReparentRequest>("EntityReparentRequest")
      .Field("entity", &EntityReparentRequest::entity)
      .Required()
      .Field("parent", &EntityReparentRequest::parent)
      .Doc("Null to put it at the top.")
      .Field("index", &EntityReparentRequest::index)
      .Doc("The position among its siblings. The last one by default.")
      .Range(0, kMaxIndex)
      .Field("keep_world_transform",
             &EntityReparentRequest::keep_world_transform)
      .Doc(
          "Keeps it in place. Otherwise its Transform keeps its values, and "
          "it may move.");

  registry.Add<EntityCreateRequest, EntityChanged>(
      "entity.create", CommandKind::kEdit,
      "Adds an entity, with all its components at once if you like.",
      CreateEntity);
  registry.Add<EntityRequest, EntityDetails>(
      "entity.get", CommandKind::kRead,
      "Returns everything about an entity, with all fields of its components.",
      GetEntity);
  registry.Add<EntityUpdateRequest, EntityChanged>(
      "entity.update", CommandKind::kEdit,
      "Changes parts of an entity. Whatever is not mentioned stays the same. "
      "Components that it lacks are added.",
      UpdateEntity);
  registry.Add<EntityDuplicateRequest, EntityChanged>(
      "entity.duplicate", CommandKind::kEdit,
      "Copies an entity and everything below it.", DuplicateEntity);
  registry.Add<EntityRequest, EntityDeleted>(
      "entity.delete", CommandKind::kEdit,
      "Deletes an entity and everything below it.", DeleteEntity);
  registry.Add<EntityReparentRequest, EntityChanged>(
      "entity.reparent", CommandKind::kEdit,
      "Moves an entity to another parent, or to another place among its "
      "siblings.",
      ReparentEntity);
}

void RegisterComponentCommands(CommandRegistry& registry) {
  TypeRegistry& types = registry.types();
  types.Struct<ComponentRequest>("ComponentRequest")
      .Field("entity", &ComponentRequest::entity)
      .Required()
      .Field("component", &ComponentRequest::component)
      .Doc("The type, such as PointLight.")
      .Required()
      .Field("fields", &ComponentRequest::fields)
      .Doc(kFieldsDoc)
      .Field("expected_revision", &ComponentRequest::expected_revision)
      .Doc(kRevisionDoc);
  types.Struct<ComponentRemoveRequest>("ComponentRemoveRequest")
      .Field("entity", &ComponentRemoveRequest::entity)
      .Required()
      .Field("component", &ComponentRemoveRequest::component)
      .Doc("The type, such as PointLight.")
      .Required()
      .Field("expected_revision", &ComponentRemoveRequest::expected_revision)
      .Doc(kRevisionDoc);
  registry.Add<ComponentRequest, EntityChanged>(
      "component.add", CommandKind::kEdit,
      "Adds a component. Fields not listed have their default.", AddComponent);
  registry.Add<ComponentRequest, EntityChanged>(
      "component.set", CommandKind::kEdit,
      "Sets fields of a component. Fields not listed are unchanged.",
      SetComponent);
  registry.Add<ComponentRemoveRequest, EntityChanged>(
      "component.remove", CommandKind::kEdit, "Removes a component.",
      RemoveComponent);
}

}  // namespace

void RegisterSceneCommands(CommandRegistry& registry) {
  RegisterSceneFileCommands(registry);
  RegisterQueryCommands(registry);
  RegisterEntityCommands(registry);
  RegisterComponentCommands(registry);
}

}  // namespace moengine
