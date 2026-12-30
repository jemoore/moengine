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

StatusOr<Entity> FindParent(const Scene& scene, const EntityId& id) {
  if (id.is_nil()) return kNullEntity;
  return scene.FindById(id);
}

// Angles are easier to write than quaternions, so commands take both.
Json WithQuaternions(const StructInfo& type, Json fields) {
  if (!fields.is_object()) return fields;
  for (auto& [name, value] : fields.items()) {
    const FieldInfo* const field = type.FindField(name);
    if (!field || field->type->kind != TypeKind::kQuat || !value.is_array() ||
        value.size() != 3 ||
        !std::all_of(value.begin(), value.end(),
                     [](const Json& number) { return number.is_number(); })) {
      continue;
    }
    const Quat q = QuatFromEulerDegrees(
        {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()});
    value = {q.x, q.y, q.z, q.w};
  }
  return fields;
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
    const Json values = WithQuaternions(*type, fields);
    MO_RETURN_IF_ERROR(
        session.scene().HasComponent(entity, *type)
            ? session.editor().SetComponent(entity, *type, values)
            : session.editor().AddComponent(entity, *type, values));
  }
  return OkStatus();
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
struct SceneState {
  std::string path;
  bool is_modified = false;
  int entity_count = 0;
};

Status CheckDiscard(const EditorSession& session, bool discard_changes) {
  if (discard_changes || !session.is_modified()) return OkStatus();
  return Status(StatusCode::kFailedPrecondition,
                "the open scene has changes that are not saved; use scene.save "
                "first, or set discard_changes");
}

SceneState StateOf(const EditorSession& session) {
  return {.path = session.scene_path(),
          .is_modified = session.is_modified(),
          .entity_count = static_cast<int>(session.scene().size())};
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
struct QueryRequest {
  std::string name;
  std::string tag;
  std::string component;
  int offset = 0;
  int limit = 200;
};
struct EntitySummary {
  EntityId entity;
  std::string name;
  EntityId parent;
  int depth = 0;
  int child_count = 0;
  std::vector<std::string> tags;
  std::vector<std::string> components;
};
struct EntityList {
  std::vector<EntitySummary> entities;
  int total = 0;
  std::optional<int> next_offset;
};

// Collects one page of a longer list.
class Page {
 public:
  Page(const Scene& scene, int offset, int limit)
      : scene_(scene), offset_(offset), limit_(limit) {}

  void Add(Entity entity, int depth) {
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

  EntityList Take() { return std::move(list_); }

 private:
  const Scene& scene_;
  const int offset_;
  const int limit_;
  EntityList list_;
};

// Calls `visit(entity, depth)` in the order of the hierarchy, for `root` or
// everything, up to `max_depth`.
template <typename Function>
void VisitTree(const Scene& scene, Entity root, std::optional<int> max_depth,
               const Function& visit) {
  std::vector<std::pair<Entity, int>> remaining;
  const auto add = [&](std::span<const Entity> entities, int depth) {
    if (max_depth && depth > *max_depth) return;
    for (size_t i = entities.size(); i-- > 0;) {
      remaining.emplace_back(entities[i], depth);
    }
  };
  if (root == kNullEntity) {
    add(scene.Roots(), 0);
  } else {
    remaining.emplace_back(root, 0);
  }
  while (!remaining.empty()) {
    const auto [entity, depth] = remaining.back();
    remaining.pop_back();
    visit(entity, depth);
    add(scene.Children(entity), depth + 1);
  }
}

StatusOr<EntityList> ListTree(const EditorSession& session,
                              const TreeRequest& request) {
  const Scene& scene = session.scene();
  MO_ASSIGN_OR_RETURN(const Entity root, FindParent(scene, request.root));
  Page page(scene, request.offset, request.limit);
  VisitTree(scene, root, request.max_depth,
            [&](Entity entity, int depth) { page.Add(entity, depth); });
  return page.Take();
}

std::string LowerCase(std::string text) {
  // Only ASCII. Other letters have to match exactly.
  for (char& c : text) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return text;
}

StatusOr<EntityList> Query(const EditorSession& session,
                           const QueryRequest& request) {
  const Scene& scene = session.scene();
  const StructInfo* type = nullptr;
  if (!request.component.empty()) {
    MO_ASSIGN_OR_RETURN(
        type, scene.components().types().FindComponent(request.component));
  }
  const std::string text = LowerCase(request.name);
  Page page(scene, request.offset, request.limit);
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

// ---- Entities -----------------------------------------------------------

struct EntityRequest {
  EntityId entity;
};
struct EntityChanged {
  EntityId entity;
  int revision = 0;
};
struct EntityCreateRequest {
  std::string name = "Entity";
  EntityId parent;
  std::optional<int> index;
  EntityId id;
  std::vector<std::string> tags;
  Json components = Json::object();
};
struct EntityDetails {
  EntityId entity;
  std::string name;
  std::vector<std::string> tags;
  EntityId parent;
  std::vector<EntityId> children;
  Json components = Json::object();
  std::vector<std::string> unknown_components;
  Vec3 rotation_degrees = Vec3(0.0f);
  Vec3 world_position = Vec3(0.0f);
  AssetRef prefab;
  bool is_prefab_part = false;
  int revision = 0;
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

EntityChanged Changed(const EditorSession& session, Entity entity) {
  return {.entity = session.scene().Id(entity),
          .revision = session.editor().Revision(entity)};
}

size_t IndexOf(const std::optional<int>& index) {
  return index ? static_cast<size_t>(*index) : Scene::kLast;
}

StatusOr<EntityChanged> CreateEntity(EditorSession& session,
                                     const EntityCreateRequest& request) {
  MO_ASSIGN_OR_RETURN(const Entity parent,
                      FindParent(session.scene(), request.parent));
  MO_ASSIGN_OR_RETURN(
      const Entity entity,
      session.editor().Create(request.name, parent, IndexOf(request.index),
                              request.id));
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
  const Name& name = *scene.TryGet<Name>(entity);
  EntityDetails details;
  details.entity = request.entity;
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
      IndexOf(request.index)));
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
  MO_RETURN_IF_ERROR(session.editor().AddComponent(
      target.entity, *target.type,
      WithQuaternions(*target.type, request.fields)));
  return Changed(session, target.entity);
}

StatusOr<EntityChanged> SetComponent(EditorSession& session,
                                     const ComponentRequest& request) {
  MO_ASSIGN_OR_RETURN(const Target target, FindTarget(session, request));
  MO_RETURN_IF_ERROR(session.editor().SetComponent(
      target.entity, *target.type,
      WithQuaternions(*target.type, request.fields)));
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
  types.Struct<SceneState>("SceneState")
      .Field("path", &SceneState::path)
      .Doc("Empty if the scene has no file yet.")
      .Field("is_modified", &SceneState::is_modified)
      .Field("entity_count", &SceneState::entity_count);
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
      "Finds entities that match all of the conditions given.", Query);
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
