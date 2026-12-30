#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "asset_files.h"
#include "moengine/core/json.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/editor/asset_commands.h"
#include "moengine/editor/editor_session.h"
#include "moengine/reflect/fields.h"
#include "moengine/scene/components.h"
#include "moengine/scene/entity_snapshot.h"
#include "moengine/scene/prefab.h"
#include "moengine/scene/scene_file.h"
#include "scene_edits.h"

namespace moengine {
namespace {

constexpr std::string_view kPrefabEnding = ".prefab.json";

struct PrefabCreateRequest {
  EntityId entity;
  std::string path;
};
struct PrefabInstantiateRequest {
  std::string prefab;
  std::optional<std::string> name;
  EntityId parent;
  std::optional<int> index;
  EntityId id;
  Json components = Json::object();
};
struct PrefabInstanceRequest {
  EntityId entity;
};
struct PrefabChanged {
  EntityId entity;
  int revision = 0;
  AssetRef prefab;
  std::vector<std::string> warnings;
};

// ---- Making prefabs --------------------------------------------------------

// By ID in the scene: the ID in the prefab.
using Sources = std::unordered_map<EntityId, EntityId>;

// Copies the values of components of `from`, except for its name. References
// are changed to those in the prefab. Those that lead out of it are removed,
// because they mean nothing in other scenes; returns how many.
int CopyComponents(const Scene& from_scene, Entity from, Scene& to_scene,
                   Entity to, const Sources& sources) {
  int removed = 0;
  const TypeRegistry& types = from_scene.components().types();
  for (const auto& [name, type] : types.components()) {
    const void* const component = from_scene.TryGetRaw(from, *type);
    if (!component) {
      if (to_scene.TryGetRaw(to, *type)) {
        to_scene.PutComponent(to, *type, nullptr);
      }
      continue;
    }
    const StructInfo::Object value = type->clone(component);
    VisitEntityRefs(*type, value.get(), [&](EntityId& reference) {
      if (reference.is_nil()) return;
      const auto it = sources.find(reference);
      if (it == sources.end()) ++removed;
      reference = it == sources.end() ? EntityId() : it->second;
    });
    to_scene.PutComponent(to, *type, value.get());
  }
  return removed;
}

struct NewPrefab {
  std::string text;
  Sources sources;
  std::vector<std::string> warnings;
};

void AddRemovedReferences(int count, NewPrefab& prefab) {
  if (count == 0) return;
  prefab.warnings.push_back(
      std::to_string(count) +
      " reference(s) to entities outside the prefab are only in this instance");
}

// Everything at and below `root`, parents first.
std::vector<Entity> Below(const Scene& scene, Entity root) {
  std::vector<Entity> result = {root};
  for (size_t i = 0; i < result.size(); ++i) {
    // Not with insert(), about which GCC 13 has a false warning here.
    for (const Entity child : scene.Children(result[i])) {
      result.push_back(child);
    }
  }
  return result;
}

// A prefab of an entity and everything below it.
StatusOr<NewPrefab> PrefabFrom(const Scene& scene, Entity entity) {
  NewPrefab result;
  const std::vector<Entity> entities = Below(scene, entity);
  for (const Entity each : entities) {
    result.sources.emplace(scene.Id(each), scene.Id(each));
  }
  Scene prefab(scene.components());
  MO_ASSIGN_OR_RETURN(const Entity root,
                      prefab.Restore(scene.Capture(entity), kNullEntity));
  int removed = 0;
  for (const Entity each : entities) {
    MO_ASSIGN_OR_RETURN(const Entity copy, prefab.FindById(scene.Id(each)));
    removed += CopyComponents(scene, each, prefab, copy, result.sources);
  }
  AddRemovedReferences(removed, result);
  // Where this one is says nothing about others.
  prefab.Edit<Transform>(
      root, [](Transform& transform) { transform.position = Vec3(0); });
  MO_ASSIGN_OR_RETURN(result.text, WritePrefab(prefab));
  return result;
}

// The prefab of an instance with everything that the instance changes, except
// for its name and where it is.
StatusOr<NewPrefab> PrefabWithOverrides(const Scene& scene, Entity instance) {
  const Prefab& current = *scene.TryGetInstance(instance)->prefab;
  NewPrefab result;
  const auto source_of = [&](Entity entity) -> std::optional<EntityId> {
    const PrefabMember* const member = scene.TryGetMember(entity);
    if (!member || member->root != instance) return std::nullopt;
    return member->source;
  };
  const std::vector<Entity> entities = Below(scene, instance);
  for (const Entity entity : entities) {
    const EntityId id = scene.Id(entity);
    result.sources.emplace(id, source_of(entity).value_or(id));
  }

  Scene prefab(scene.components());
  MO_ASSIGN_OR_RETURN(
      const Entity root,
      prefab.Restore(current.scene->Capture(current.root), kNullEntity));
  // Parts that the instance lacks.
  for (const Entity part : current.scene->InOrder()) {
    const EntityId id = current.scene->Id(part);
    if (scene.FindMember(instance, id) != kNullEntity) continue;
    const StatusOr<Entity> copy = prefab.FindById(id);
    if (copy.ok()) prefab.Destroy(*copy);
  }
  // Entities that it adds. What is below them comes along.
  for (const Entity entity : entities) {
    if (source_of(entity) || !source_of(scene.Parent(entity))) continue;
    MO_ASSIGN_OR_RETURN(
        const Entity parent,
        prefab.FindById(result.sources.at(scene.Id(scene.Parent(entity)))));
    MO_RETURN_IF_ERROR(
        prefab
            .Restore(scene.Capture(entity), parent, scene.SiblingIndex(entity))
            .status());
  }
  const Name name = *prefab.TryGet<Name>(root);
  const Transform transform = *prefab.TryGet<Transform>(root);
  int removed = 0;
  for (const Entity entity : entities) {
    MO_ASSIGN_OR_RETURN(const Entity copy,
                        prefab.FindById(result.sources.at(scene.Id(entity))));
    removed += CopyComponents(scene, entity, prefab, copy, result.sources);
  }
  AddRemovedReferences(removed, result);
  prefab.Edit<Name>(root, [&](Name& value) { value.name = name.name; });
  prefab.Edit<Transform>(root, [&](Transform& value) {
    value.position = transform.position;
    value.rotation = transform.rotation;
  });
  MO_ASSIGN_OR_RETURN(result.text, WritePrefab(prefab));
  return result;
}

// Finds mistakes before the file is written. `id` is nil for a new prefab.
Status CheckPrefab(EditorSession& session, const AssetId& id,
                   NewPrefab& prefab) {
  MO_ASSIGN_OR_RETURN(
      Prefab parsed,
      ParsePrefab(session.components(), prefab.text, &session.prefabs()));
  if (!id.is_nil() && UsesPrefab(*parsed.scene, id)) {
    return Status(StatusCode::kFailedPrecondition,
                  "the prefab would contain itself");
  }
  if (parsed.depth > kMaxPrefabDepth) {
    return Status(StatusCode::kResourceExhausted,
                  "prefabs would be nested deeper than " +
                      std::to_string(kMaxPrefabDepth) + " levels");
  }
  prefab.warnings.insert(prefab.warnings.end(), parsed.warnings.begin(),
                         parsed.warnings.end());
  return OkStatus();
}

// Makes `entity`, from which `prefab` was made, an instance of it.
StatusOr<Entity> UsePrefab(EditorSession& session, const AssetRef& asset,
                           Entity entity, NewPrefab& prefab) {
  const EntityId id = session.scene().Id(entity);
  MO_ASSIGN_OR_RETURN(std::shared_ptr<const Prefab> loaded,
                      session.prefabs().Load(asset));
  MO_RETURN_IF_ERROR(
      session.editor()
          .ReplaceByInstance(entity, std::move(loaded), asset, prefab.sources)
          .status());
  MO_ASSIGN_OR_RETURN(const std::vector<std::string> warnings,
                      session.UpdateInstances(asset.id));
  prefab.warnings.insert(prefab.warnings.end(), warnings.begin(),
                         warnings.end());
  return session.scene().FindById(id);
}

PrefabChanged ChangedPrefab(const EditorSession& session, Entity entity,
                            AssetRef asset, std::vector<std::string> warnings) {
  return {.entity = session.scene().Id(entity),
          .revision = session.editor().Revision(entity),
          .prefab = std::move(asset),
          .warnings = std::move(warnings)};
}

StatusOr<PrefabChanged> CreatePrefab(const Project& project,
                                     EditorSession& session,
                                     const PrefabCreateRequest& request) {
  MO_ASSIGN_OR_RETURN(const std::string path, AssetFilePath(request.path));
  if (!path.ends_with(kPrefabEnding)) {
    return Status(StatusCode::kInvalidArgument,
                  "the path of a prefab ends with .prefab.json");
  }
  MO_ASSIGN_OR_RETURN(const bool exists, project.files().Exists(path));
  if (exists) {
    return Status(StatusCode::kAlreadyExists,
                  "\"" + path + "\" already exists");
  }
  MO_ASSIGN_OR_RETURN(const Entity entity,
                      session.scene().FindById(request.entity));
  const PrefabMember* const member = session.scene().TryGetMember(entity);
  if (member && member->root != entity) {
    return Status(StatusCode::kFailedPrecondition,
                  "the entity is part of a prefab instance; use prefab.unpack "
                  "on the instance first");
  }
  MO_ASSIGN_OR_RETURN(AssetFileChange files,
                      AssetFileChange::Begin(session, project));
  MO_ASSIGN_OR_RETURN(NewPrefab prefab, PrefabFrom(session.scene(), entity));
  MO_RETURN_IF_ERROR(CheckPrefab(session, AssetId(), prefab));

  const auto create = [&]() -> StatusOr<PrefabChanged> {
    MO_RETURN_IF_ERROR(files.Write(path, prefab.text));
    MO_RETURN_IF_ERROR(files.Finish());
    MO_ASSIGN_OR_RETURN(const AssetRef asset, AssetFromFile(project, path));
    MO_ASSIGN_OR_RETURN(const Entity instance,
                        UsePrefab(session, asset, entity, prefab));
    return ChangedPrefab(session, instance, asset, std::move(prefab.warnings));
  };
  StatusOr<PrefabChanged> result = create();
  if (!result.ok()) files.Revert();
  return result;
}

// ---- Instances -------------------------------------------------------------

StatusOr<PrefabChanged> InstantiatePrefab(
    const Project& project, EditorSession& session,
    const PrefabInstantiateRequest& request) {
  StatusOr<AssetRef> asset = FindAsset(project, request.prefab);
  if (!asset.ok()) {
    // Another program may just have added it.
    MO_RETURN_IF_ERROR(session.RefreshAssets());
    asset = FindAsset(project, request.prefab);
  }
  if (!asset.ok()) return asset.status();
  if (project.assets().Find(asset->id)->type != AssetType::kPrefab) {
    return Status(StatusCode::kInvalidArgument,
                  "\"" + asset->path + "\" is not a prefab");
  }
  MO_ASSIGN_OR_RETURN(const Entity parent,
                      FindParent(session.scene(), request.parent));
  MO_ASSIGN_OR_RETURN(const std::shared_ptr<const Prefab> prefab,
                      session.prefabs().Load(*asset));
  const std::string name =
      request.name.value_or(prefab->scene->TryGet<Name>(prefab->root)->name);
  MO_ASSIGN_OR_RETURN(
      const Entity root,
      session.editor().Instantiate(prefab, *asset, name, parent,
                                   SiblingIndexOf(request.index), request.id));
  MO_RETURN_IF_ERROR(PutComponents(session, root, request.components));
  return ChangedPrefab(session, root, *asset, prefab->warnings);
}

struct Instance {
  Entity root = kNullEntity;
  AssetRef asset;
};

StatusOr<Instance> FindInstance(const EditorSession& session,
                                const EntityId& id) {
  const Scene& scene = session.scene();
  MO_ASSIGN_OR_RETURN(const Entity entity, scene.FindById(id));
  const PrefabInstance* const instance = scene.TryGetInstance(entity);
  if (instance) return Instance{.root = entity, .asset = instance->asset};
  const PrefabMember* const member = scene.TryGetMember(entity);
  return Status(StatusCode::kFailedPrecondition,
                member ? "the entity is only a part of the instance " +
                             scene.Id(member->root).ToString()
                       : "the entity is not a prefab instance");
}

StatusOr<PrefabChanged> ApplyOverrides(const Project& project,
                                       EditorSession& session,
                                       const PrefabInstanceRequest& request) {
  MO_RETURN_IF_ERROR(FindInstance(session, request.entity).status());
  MO_ASSIGN_OR_RETURN(AssetFileChange files,
                      AssetFileChange::Begin(session, project));
  MO_ASSIGN_OR_RETURN(Instance instance, FindInstance(session, request.entity));
  const std::optional<AssetSource> source =
      project.assets().FindSource(instance.asset.id);
  if (!source) {
    return Status(StatusCode::kNotFound, "the prefab does not exist any more");
  }
  // Compared with the file as it is now, which another program may have changed
  // since the scene was opened.
  MO_RETURN_IF_ERROR(session.UpdateInstances(instance.asset.id).status());
  MO_ASSIGN_OR_RETURN(instance, FindInstance(session, request.entity));
  if (!session.scene().TryGetInstance(instance.root)->prefab) {
    return Status(StatusCode::kFailedPrecondition,
                  "the prefab could not be loaded");
  }
  MO_ASSIGN_OR_RETURN(NewPrefab prefab,
                      PrefabWithOverrides(session.scene(), instance.root));
  MO_RETURN_IF_ERROR(CheckPrefab(session, instance.asset.id, prefab));

  const auto apply = [&]() -> StatusOr<PrefabChanged> {
    MO_RETURN_IF_ERROR(files.Write(source->path, prefab.text));
    MO_RETURN_IF_ERROR(files.Finish());
    MO_ASSIGN_OR_RETURN(const Entity entity, UsePrefab(session, instance.asset,
                                                       instance.root, prefab));
    return ChangedPrefab(session, entity, instance.asset,
                         std::move(prefab.warnings));
  };
  StatusOr<PrefabChanged> result = apply();
  if (!result.ok()) files.Revert();
  return result;
}

StatusOr<PrefabChanged> RevertOverrides(EditorSession& session,
                                        const PrefabInstanceRequest& request) {
  MO_ASSIGN_OR_RETURN(const Instance instance,
                      FindInstance(session, request.entity));
  MO_ASSIGN_OR_RETURN(const std::shared_ptr<const Prefab> prefab,
                      session.prefabs().Load(instance.asset));
  const Scene& scene = session.scene();
  SceneEditor& editor = session.editor();
  const std::string name = scene.TryGet<Name>(instance.root)->name;
  Transform transform = *scene.TryGet<Transform>(instance.root);
  transform.scale = prefab->scene->TryGet<Transform>(prefab->root)->scale;
  const Entity parent = scene.Parent(instance.root);
  const size_t index = scene.SiblingIndex(instance.root);
  editor.Destroy(instance.root);
  MO_ASSIGN_OR_RETURN(const Entity root,
                      editor.Instantiate(prefab, instance.asset, name, parent,
                                         index, request.entity));
  const StructInfo& type = *session.components().types().Find<Transform>();
  MO_ASSIGN_OR_RETURN(const Json fields,
                      GetFields(type, &transform, FieldSelection::kAll));
  MO_RETURN_IF_ERROR(editor.SetComponent(root, type, fields));
  return ChangedPrefab(session, root, instance.asset, {});
}

StatusOr<EntityChanged> Unpack(EditorSession& session,
                               const PrefabInstanceRequest& request) {
  MO_ASSIGN_OR_RETURN(const Instance instance,
                      FindInstance(session, request.entity));
  session.editor().Unpack(instance.root);
  return Changed(session, instance.root);
}

void RegisterStructs(TypeRegistry& types) {
  types.Struct<PrefabCreateRequest>("PrefabCreateRequest")
      .Field("entity", &PrefabCreateRequest::entity)
      .Required()
      .Field("path", &PrefabCreateRequest::path)
      .Doc("Of the new file, such as prefabs/enemy.prefab.json.")
      .Required();
  types.Struct<PrefabInstantiateRequest>("PrefabInstantiateRequest")
      .Field("prefab", &PrefabInstantiateRequest::prefab)
      .Doc("Its path, such as prefabs/enemy.prefab.json, or its ID.")
      .Required()
      .Field("name", &PrefabInstantiateRequest::name)
      .Doc("That of the prefab by default.")
      .Field("parent", &PrefabInstantiateRequest::parent)
      .Doc("Null for an entity at the top.")
      .Field("index", &PrefabInstantiateRequest::index)
      .Doc("The position among its siblings. The last one by default.")
      .Range(0, 1e6)
      .Field("id", &PrefabInstantiateRequest::id)
      .Doc("A new ID by default.")
      .Field("components", &PrefabInstantiateRequest::components)
      .Doc(
          "What is different from the prefab, such as {\"Transform\": "
          "{\"position\": [0, 1, 0]}}.");
  types.Struct<PrefabInstanceRequest>("PrefabInstanceRequest")
      .Field("entity", &PrefabInstanceRequest::entity)
      .Doc("The topmost entity of the instance.")
      .Required();
  types.Struct<PrefabChanged>("PrefabChanged")
      .Field("entity", &PrefabChanged::entity)
      .Doc("The topmost entity of the instance.")
      .Field("revision", &PrefabChanged::revision)
      .Field("prefab", &PrefabChanged::prefab)
      .Field("warnings", &PrefabChanged::warnings);
}

}  // namespace

void RegisterPrefabCommands(CommandRegistry& registry,
                            const std::unique_ptr<Project>& project) {
  RegisterStructs(registry.types());
  registry.Add<PrefabCreateRequest, PrefabChanged>(
      "prefab.create", CommandKind::kEditWithFiles,
      "Makes a prefab of an entity and everything below it. The entity becomes "
      "its first instance and stays as it is, but what is below it gets other "
      "IDs. Undo leaves the file.",
      [&project](EditorSession& session, const PrefabCreateRequest& request) {
        return CreatePrefab(*project, session, request);
      });
  registry.Add<PrefabInstantiateRequest, PrefabChanged>(
      "prefab.instantiate", CommandKind::kEdit,
      "Adds an instance of a prefab to the scene.",
      [&project](EditorSession& session,
                 const PrefabInstantiateRequest& request) {
        return InstantiatePrefab(*project, session, request);
      });
  registry.Add<PrefabInstanceRequest, PrefabChanged>(
      "prefab.apply_overrides", CommandKind::kEditWithFiles,
      "Changes the prefab to be like this instance, except for its name, "
      "position and rotation. All other instances follow, but keep what they "
      "change themselves. Undo leaves the file.",
      [&project](EditorSession& session, const PrefabInstanceRequest& request) {
        return ApplyOverrides(*project, session, request);
      });
  registry.Add<PrefabInstanceRequest, PrefabChanged>(
      "prefab.revert_overrides", CommandKind::kEdit,
      "Makes an instance like its prefab again, except for its name, position "
      "and rotation. Entities that were added to it are deleted.",
      RevertOverrides);
  registry.Add<PrefabInstanceRequest, EntityChanged>(
      "prefab.unpack", CommandKind::kEdit,
      "Turns an instance into ordinary entities, which no longer follow the "
      "prefab.",
      Unpack);
}

}  // namespace moengine
