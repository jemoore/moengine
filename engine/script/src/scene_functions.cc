#include "moengine/script/scene_functions.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "component_fields.h"
#include "moengine/core/math.h"
#include "moengine/reflect/suggest.h"
#include "moengine/scene/components.h"
#include "moengine/script/script_value.h"

namespace moengine {
namespace {

Status Invalid(std::string message) {
  return Status(StatusCode::kInvalidArgument, std::move(message));
}

StatusOr<Scene*> SceneOf(const ScriptContext& context) {
  if (context.scene) return context.scene;
  return Status(StatusCode::kFailedPrecondition, "there is no scene");
}

// The scene, if `entity` is alive in it.
StatusOr<Scene*> SceneWith(const ScriptContext& context, Entity entity) {
  MO_ASSIGN_OR_RETURN(Scene* const scene, SceneOf(context));
  if (scene->IsAlive(entity)) return scene;
  return Status(StatusCode::kFailedPrecondition, "the entity was destroyed");
}

// The scene, if the entity still has the component.
StatusOr<Scene*> SceneWith(const ScriptContext& context,
                           const ComponentRef& component) {
  MO_ASSIGN_OR_RETURN(Scene* const scene, SceneWith(context, component.entity));
  if (scene->HasComponent(component.entity, *component.type)) return scene;
  return Status(StatusCode::kFailedPrecondition,
                std::format("the {} was removed", component.type->name));
}

std::optional<Entity> OrNil(Entity entity) {
  return entity == kNullEntity ? std::nullopt : std::optional(entity);
}

// ---- Scene -----------------------------------------------------------------

EntityId NextId(ScriptContext& context) {
  std::array<uint8_t, 16> number = {};
  ++context.created;
  for (size_t i = 0; i < sizeof(uint64_t); ++i) {
    number.at(i) = static_cast<uint8_t>(context.created >> (8 * i));
  }
  return EntityId::Derive(context.id_space, EntityId(Uuid(number)));
}

StatusOr<Entity> CreateEntity(ScriptContext& context, const std::string& name,
                              Entity parent) {
  MO_ASSIGN_OR_RETURN(Scene* const scene, SceneOf(context));
  if (parent != kNullEntity) {
    MO_RETURN_IF_ERROR(SceneWith(context, parent).status());
  }
  return scene->CreateWithId(NextId(context), name, parent);
}

struct SpawnOptions {
  std::optional<Vec3> position;
  std::optional<Quat> rotation;
  std::optional<Vec3> scale;
  std::optional<Entity> parent;
  std::optional<std::string> name;
  std::optional<ScriptTable> properties;
};

template <typename T>
Status ReadOption(const ScriptField& field, std::optional<T>& option) {
  option = ScriptType<T>::From(field.value);
  if (option) return OkStatus();
  return Invalid(std::format("option \"{}\" must be of type {}, not {}",
                             field.name, ScriptType<T>::Name(),
                             TypeNameOf(field.value)));
}

StatusOr<SpawnOptions> ReadSpawnOptions(const ScriptTable& table) {
  SpawnOptions options;
  for (const ScriptField& field : table.fields) {
    if (field.name == "position") {
      MO_RETURN_IF_ERROR(ReadOption(field, options.position));
    } else if (field.name == "rotation") {
      MO_RETURN_IF_ERROR(ReadOption(field, options.rotation));
    } else if (field.name == "scale") {
      MO_RETURN_IF_ERROR(ReadOption(field, options.scale));
    } else if (field.name == "parent") {
      MO_RETURN_IF_ERROR(ReadOption(field, options.parent));
    } else if (field.name == "name") {
      MO_RETURN_IF_ERROR(ReadOption(field, options.name));
    } else if (field.name == "properties") {
      MO_RETURN_IF_ERROR(ReadOption(field, options.properties));
    } else {
      constexpr auto kNames = std::to_array<std::string_view>(
          {"position", "rotation", "scale", "parent", "name", "properties"});
      return Invalid(std::format("there is no option \"{}\"{}", field.name,
                                 DidYouMean(field.name, kNames)));
    }
  }
  return options;
}

StatusOr<Entity> Spawn(ScriptContext& context, const std::string& path,
                       const std::optional<ScriptTable>& table) {
  MO_ASSIGN_OR_RETURN(Scene* const scene, SceneOf(context));
  MO_ASSIGN_OR_RETURN(const SpawnOptions options,
                      ReadSpawnOptions(table.value_or(ScriptTable())));
  if (options.parent) {
    MO_RETURN_IF_ERROR(SceneWith(context, *options.parent).status());
  }
  if (!context.find_asset || !context.load_prefab) {
    return Status(StatusCode::kNotFound, "there are no prefabs");
  }
  MO_ASSIGN_OR_RETURN(const AssetRef asset, context.find_asset(path));
  MO_ASSIGN_OR_RETURN(std::shared_ptr<const Prefab> prefab,
                      context.load_prefab(asset));

  const Scene& source = *prefab->scene;
  const std::string name =
      options.name.value_or(source.TryGet<Name>(prefab->root)->name);
  // Checked before anything is created.
  Transform transform = *source.TryGet<Transform>(prefab->root);
  transform.position = options.position.value_or(transform.position);
  transform.rotation = options.rotation.value_or(transform.rotation);
  transform.scale = options.scale.value_or(transform.scale);
  const StructInfo& type = *scene->components().types().Find<Transform>();
  ScriptTable values;
  values.Set("position", transform.position);
  values.Set("rotation", transform.rotation);
  values.Set("scale", transform.scale);
  MO_ASSIGN_OR_RETURN(const Json fields, FieldsToJson(type, values, context));
  MO_ASSIGN_OR_RETURN(
      const Entity entity,
      scene->Instantiate(std::move(prefab), asset, NextId(context), name,
                         options.parent.value_or(kNullEntity)));
  Status status = scene->SetComponent(entity, type, fields);
  if (status.ok() && options.properties) {
    status = context.set_properties
                 ? context.set_properties(entity, *options.properties)
                 : Invalid("there are no scripts with properties");
  }
  if (!status.ok()) {
    scene->Destroy(entity);
    return status;
  }
  return entity;
}

void RegisterScene(FunctionRegistry& f, ScriptContext& context) {
  f.Add(
      "Scene.create", {"name", "parent"},
      "Creates an entity, below `parent` or at the top.",
      [&context](const std::string& name, const std::optional<Entity>& parent) {
        return CreateEntity(context, name, parent.value_or(kNullEntity));
      });
  f.Add(
      "Scene.spawn", {"prefab", "options"},
      "Creates a copy of a prefab, such as \"prefabs/explosion\", and returns "
      "its root. Options are `position`, `rotation` and `scale`, relative to "
      "the parent, `parent`, `name`, and `properties` with values for those "
      "that its scripts declare.",
      [&context](const std::string& prefab,
                 const std::optional<ScriptTable>& options) {
        return Spawn(context, prefab, options);
      });
  f.Add("Scene.find", {"name"},
        "The first entity in the hierarchy with this name, or nil.",
        [&context](const std::string& name) -> StatusOr<std::optional<Entity>> {
          MO_ASSIGN_OR_RETURN(const Scene* const scene, SceneOf(context));
          for (const Entity entity : scene->InOrder()) {
            if (scene->TryGet<Name>(entity)->name == name) return entity;
          }
          return std::nullopt;
        });
  f.Add("Scene.find_all_with_tag", {"tag"},
        "A list of all entities with this tag, in the order of the hierarchy.",
        [&context](const std::string& tag) -> StatusOr<std::vector<Entity>> {
          MO_ASSIGN_OR_RETURN(Scene* const scene, SceneOf(context));
          std::vector<Entity> found = scene->InOrder();
          std::erase_if(found, [&](Entity entity) {
            const std::vector<std::string>& tags =
                scene->TryGet<Name>(entity)->tags;
            return std::ranges::find(tags, tag) == tags.end();
          });
          return found;
        });
  f.Add("Scene.find_all_with", {"component"},
        "A list of all entities with a component, such as \"PointLight\", in "
        "the order of the hierarchy.",
        [&context](
            const std::string& component) -> StatusOr<std::vector<Entity>> {
          MO_ASSIGN_OR_RETURN(Scene* const scene, SceneOf(context));
          MO_ASSIGN_OR_RETURN(
              const StructInfo* const type,
              scene->components().types().FindComponent(component));
          std::vector<Entity> found = scene->InOrder();
          std::erase_if(found, [&](Entity entity) {
            return !scene->HasComponent(entity, *type);
          });
          return found;
        });
}

// ---- Entities --------------------------------------------------------------

StatusOr<ComponentRef> AddToEntity(const ScriptContext& context, Entity entity,
                                   const std::string& component,
                                   const std::optional<ScriptTable>& values) {
  MO_ASSIGN_OR_RETURN(Scene* const scene, SceneWith(context, entity));
  MO_ASSIGN_OR_RETURN(const StructInfo* const type,
                      scene->components().types().FindComponent(component));
  MO_ASSIGN_OR_RETURN(
      const Json fields,
      FieldsToJson(*type, values.value_or(ScriptTable()), context));
  MO_RETURN_IF_ERROR(scene->AddComponent(entity, *type, fields));
  return ComponentRef{.entity = entity, .type = type};
}

StatusOr<std::optional<ComponentRef>> GetFromEntity(
    const ScriptContext& context, Entity entity, std::string_view component) {
  MO_ASSIGN_OR_RETURN(const Scene* const scene, SceneWith(context, entity));
  MO_ASSIGN_OR_RETURN(const StructInfo* const type,
                      scene->components().types().FindComponent(component));
  if (!scene->HasComponent(entity, *type)) return std::nullopt;
  return ComponentRef{.entity = entity, .type = type};
}

// entity.PointLight
StatusOr<ScriptValue> GetEntityField(const ScriptContext& context,
                                     const ScriptValue& object,
                                     std::string_view name) {
  const Entity entity = std::get<Entity>(object);
  MO_ASSIGN_OR_RETURN(const std::optional<ComponentRef> component,
                      GetFromEntity(context, entity, name));
  if (component) return ScriptValue(*component);
  return Status(
      StatusCode::kNotFound,
      std::format("the entity \"{}\" has no {}; use get to receive nil",
                  context.scene->TryGet<Name>(entity)->name, name));
}

void RegisterEntityBasics(FunctionRegistry& f, ScriptContext& context) {
  f.Add("Entity:destroy", {"self"},
        "Destroys the entity and everything below it, after all scripts had "
        "their turn. Until then it is still valid.",
        [&context](Entity entity) -> Status {
          MO_ASSIGN_OR_RETURN(Scene* const scene, SceneWith(context, entity));
          scene->QueueDestroy(entity);
          return OkStatus();
        });
  f.Add("Entity:is_valid", {"self"},
        "Whether the entity still exists. Everything else fails if not.",
        [&context](Entity entity) {
          return context.scene && context.scene->IsAlive(entity);
        });
  f.Add("Entity:id", {"self"}, "The ID, as in the scene's file.",
        [&context](Entity entity) -> StatusOr<std::string> {
          MO_ASSIGN_OR_RETURN(const Scene* const scene,
                              SceneWith(context, entity));
          return scene->Id(entity).ToString();
        });
  f.AddProperty(
      "Entity:name", "The name, which other entities may have too.",
      [&context](Entity entity) -> StatusOr<std::string> {
        MO_ASSIGN_OR_RETURN(const Scene* const scene,
                            SceneWith(context, entity));
        return scene->TryGet<Name>(entity)->name;
      },
      [&context](Entity entity, const std::string& value) -> Status {
        MO_ASSIGN_OR_RETURN(Scene* const scene, SceneWith(context, entity));
        scene->Edit<Name>(entity, [&](Name& name) { name.name = value; });
        return OkStatus();
      });
}

void RegisterEntityComponents(FunctionRegistry& f, ScriptContext& context) {
  f.Add("Entity:add", {"self", "component", "values"},
        "Adds a component, such as \"PointLight\", with values for some of its "
        "fields.",
        [&context](Entity entity, const std::string& component,
                   const std::optional<ScriptTable>& values) {
          return AddToEntity(context, entity, component, values);
        });
  f.Add("Entity:remove", {"self", "component"},
        "Removes a component. Name and Transform cannot be removed.",
        [&context](Entity entity, const std::string& component) -> Status {
          MO_ASSIGN_OR_RETURN(Scene* const scene, SceneWith(context, entity));
          MO_ASSIGN_OR_RETURN(
              const StructInfo* const type,
              scene->components().types().FindComponent(component));
          return scene->RemoveComponent(entity, *type);
        });
  f.Add("Entity:has", {"self", "component"},
        "Whether the entity has a component.",
        [&context](Entity entity,
                   const std::string& component) -> StatusOr<bool> {
          MO_ASSIGN_OR_RETURN(const std::optional<ComponentRef> found,
                              GetFromEntity(context, entity, component));
          return found.has_value();
        });
  f.Add("Entity:get", {"self", "component"},
        "A component, or nil if the entity has none. `entity.PointLight` does "
        "the same, but fails if there is none.",
        [&context](Entity entity, const std::string& component) {
          return GetFromEntity(context, entity, component);
        });
  f.SetFieldAccess(
      "Entity",
      {.get =
           [&context](const ScriptValue& object, std::string_view name) {
             return GetEntityField(context, object, name);
           },
       .set = [](const ScriptValue& /*object*/, std::string_view name,
                 const ScriptValue& /*value*/) -> Status {
         return Invalid(std::format(
             "\"{}\" of an entity cannot be set; change the fields of its "
             "components, or keep your own data in the script",
             name));
       }});
}

void RegisterHierarchy(FunctionRegistry& f, ScriptContext& context) {
  f.Add("Entity:parent", {"self"}, "The parent, or nil at the top.",
        [&context](Entity entity) -> StatusOr<std::optional<Entity>> {
          MO_ASSIGN_OR_RETURN(const Scene* const scene,
                              SceneWith(context, entity));
          return OrNil(scene->Parent(entity));
        });
  f.Add("Entity:set_parent", {"self", "parent", "keep_world"},
        "Moves the entity below another one, or to the top if it is nil. With "
        "`keep_world`, it stays where it is in the world. Otherwise its "
        "Transform stays the same.",
        [&context](Entity entity, const std::optional<Entity>& parent,
                   const std::optional<bool>& keep_world) -> Status {
          MO_ASSIGN_OR_RETURN(Scene* const scene, SceneWith(context, entity));
          if (parent) MO_RETURN_IF_ERROR(SceneWith(context, *parent).status());
          return scene->SetParent(entity, parent.value_or(kNullEntity),
                                  keep_world.value_or(false)
                                      ? Scene::Keep::kWorld
                                      : Scene::Keep::kLocal);
        });
  f.Add("Entity:children", {"self"}, "A list of the entities directly below.",
        [&context](Entity entity) -> StatusOr<std::vector<Entity>> {
          MO_ASSIGN_OR_RETURN(const Scene* const scene,
                              SceneWith(context, entity));
          const std::span<const Entity> children = scene->Children(entity);
          return std::vector<Entity>(children.begin(), children.end());
        });
}

void RegisterTags(FunctionRegistry& f, ScriptContext& context) {
  f.Add("Entity:has_tag", {"self", "tag"}, "Whether the entity has a tag.",
        [&context](Entity entity, const std::string& tag) -> StatusOr<bool> {
          MO_ASSIGN_OR_RETURN(const Scene* const scene,
                              SceneWith(context, entity));
          const std::vector<std::string>& tags =
              scene->TryGet<Name>(entity)->tags;
          return std::ranges::find(tags, tag) != tags.end();
        });
  f.Add("Entity:add_tag", {"self", "tag"},
        "Adds a tag, unless the entity has it already.",
        [&context](Entity entity, const std::string& tag) -> Status {
          MO_ASSIGN_OR_RETURN(Scene* const scene, SceneWith(context, entity));
          scene->Edit<Name>(entity, [&](Name& name) {
            if (std::ranges::find(name.tags, tag) == name.tags.end()) {
              name.tags.push_back(tag);
            }
          });
          return OkStatus();
        });
  f.Add("Entity:remove_tag", {"self", "tag"},
        "Removes a tag, if the entity has it.",
        [&context](Entity entity, const std::string& tag) -> Status {
          MO_ASSIGN_OR_RETURN(Scene* const scene, SceneWith(context, entity));
          scene->Edit<Name>(entity,
                            [&](Name& name) { std::erase(name.tags, tag); });
          return OkStatus();
        });
}

// ---- Components ------------------------------------------------------------

void RegisterComponentFields(FunctionRegistry& f, ScriptContext& context) {
  f.SetFieldAccess(
      "Component",
      {.get = [&context](const ScriptValue& object,
                         std::string_view name) -> StatusOr<ScriptValue> {
         const auto& component = std::get<ComponentRef>(object);
         MO_ASSIGN_OR_RETURN(const Scene* const scene,
                             SceneWith(context, component));
         MO_ASSIGN_OR_RETURN(const FieldInfo* const field,
                             FindField(*component.type, name));
         const void* const data =
             scene->TryGetRaw(component.entity, *component.type);
         return ReadField(*field->type, field->AddressIn(data), *scene);
       },
       .set = [&context](const ScriptValue& object, std::string_view name,
                         const ScriptValue& value) -> Status {
         const auto& component = std::get<ComponentRef>(object);
         MO_ASSIGN_OR_RETURN(Scene* const scene, SceneWith(context, component));
         ScriptTable values;
         values.Set(name, value);
         MO_ASSIGN_OR_RETURN(const Json fields,
                             FieldsToJson(*component.type, values, context));
         return scene->SetComponent(component.entity, *component.type, fields);
       }});
  f.Add("Component:entity", {"self"}, "The entity that has this component.",
        [&context](const ComponentRef& component) -> StatusOr<Entity> {
          MO_RETURN_IF_ERROR(SceneWith(context, component).status());
          return component.entity;
        });
}

// ---- Transform -------------------------------------------------------------

struct TransformRef {
  Scene* scene;
  Entity entity;

  const Transform& operator*() const {
    return *scene->TryGet<Transform>(entity);
  }
  // Fails if a number is not finite.
  Status Set(std::string_view field, const ScriptValue& value) const {
    const StructInfo& type = *scene->components().types().Find<Transform>();
    ScriptTable values;
    values.Set(field, value);
    MO_ASSIGN_OR_RETURN(const Json fields, FieldsToJson(type, values, {}));
    return scene->SetComponent(entity, type, fields);
  }
};

StatusOr<TransformRef> TransformOf(const ScriptContext& context,
                                   const ComponentRef& component) {
  MO_ASSIGN_OR_RETURN(Scene* const scene, SceneWith(context, component));
  if (component.type != scene->components().types().Find<Transform>()) {
    return Invalid(
        std::format("this needs a Transform, not a {}", component.type->name));
  }
  return TransformRef{.scene = scene, .entity = component.entity};
}

// From world space to the space of the parent.
StatusOr<Mat4> ToParentSpace(const TransformRef& transform) {
  const Entity parent = transform.scene->Parent(transform.entity);
  if (parent == kNullEntity) return Mat4(1.0f);
  const Mat4& matrix = transform.scene->WorldMatrix(parent);
  if (!(std::abs(glm::determinant(Mat3(matrix))) > 0)) {
    return Status(StatusCode::kFailedPrecondition,
                  "the parent has a scale of zero");
  }
  return glm::inverse(matrix);
}

// Parents with uneven scale also shear what is below them, which this ignores.
Quat WorldRotation(const TransformRef& transform) {
  Quat rotation = glm::identity<Quat>();
  for (Entity entity = transform.entity; entity != kNullEntity;
       entity = transform.scene->Parent(entity)) {
    rotation = transform.scene->TryGet<Transform>(entity)->rotation * rotation;
  }
  return glm::normalize(rotation);
}

Status SetWorldRotation(const TransformRef& transform, const Quat& rotation) {
  const Entity parent = transform.scene->Parent(transform.entity);
  Quat local = rotation;
  if (parent != kNullEntity) {
    const TransformRef above{.scene = transform.scene, .entity = parent};
    local = glm::conjugate(WorldRotation(above)) * rotation;
  }
  return transform.Set("rotation", local);
}

void RegisterTransformProperties(FunctionRegistry& f, ScriptContext& context) {
  f.AddProperty(
      "Transform:world_position", "Where the entity is in the world.",
      [&context](const ComponentRef& self) -> StatusOr<Vec3> {
        MO_ASSIGN_OR_RETURN(const TransformRef transform,
                            TransformOf(context, self));
        return Vec3(transform.scene->WorldMatrix(transform.entity)[3]);
      },
      [&context](const ComponentRef& self, const Vec3& position) -> Status {
        MO_ASSIGN_OR_RETURN(const TransformRef transform,
                            TransformOf(context, self));
        MO_ASSIGN_OR_RETURN(const Mat4 to_parent, ToParentSpace(transform));
        return transform.Set("position", Vec3(to_parent * Vec4(position, 1)));
      });
  f.AddProperty(
      "Transform:world_rotation",
      "The rotation in the world, which includes those of all parents.",
      [&context](const ComponentRef& self) -> StatusOr<Quat> {
        MO_ASSIGN_OR_RETURN(const TransformRef transform,
                            TransformOf(context, self));
        return WorldRotation(transform);
      },
      [&context](const ComponentRef& self, const Quat& rotation) -> Status {
        MO_ASSIGN_OR_RETURN(const TransformRef transform,
                            TransformOf(context, self));
        return SetWorldRotation(transform, rotation);
      });
  f.AddProperty(
      "Transform:euler",
      "`rotation` as angles in degrees, see Quat.from_euler.",
      [&context](const ComponentRef& self) -> StatusOr<Vec3> {
        MO_ASSIGN_OR_RETURN(const TransformRef transform,
                            TransformOf(context, self));
        return EulerDegreesFromQuat((*transform).rotation);
      },
      [&context](const ComponentRef& self, const Vec3& degrees) -> Status {
        MO_ASSIGN_OR_RETURN(const TransformRef transform,
                            TransformOf(context, self));
        return transform.Set("rotation", QuatFromEulerDegrees(degrees));
      });
}

// A direction of the entity in the world.
auto Direction(ScriptContext& context, const Vec3& local) {
  return [&context, local](const ComponentRef& self) -> StatusOr<Vec3> {
    MO_ASSIGN_OR_RETURN(const TransformRef transform,
                        TransformOf(context, self));
    return WorldRotation(transform) * local;
  };
}

StatusOr<Vec3> TargetPosition(const ScriptContext& context,
                              const ScriptValue& target) {
  if (const auto* const position = std::get_if<Vec3>(&target)) return *position;
  if (const auto* const entity = std::get_if<Entity>(&target)) {
    MO_ASSIGN_OR_RETURN(const Scene* const scene, SceneWith(context, *entity));
    return Vec3(scene->WorldMatrix(*entity)[3]);
  }
  return Invalid(std::format("the target must be a Vec3 or an Entity, not {}",
                             TypeNameOf(target)));
}

Status LookAt(const ScriptContext& context, const ComponentRef& self,
              const ScriptValue& target, const std::optional<Vec3>& up) {
  MO_ASSIGN_OR_RETURN(const TransformRef transform, TransformOf(context, self));
  MO_ASSIGN_OR_RETURN(const Vec3 position, TargetPosition(context, target));
  const Vec3 from = Vec3(transform.scene->WorldMatrix(transform.entity)[3]);
  const std::optional<Quat> rotation =
      LookRotation(position - from, up.value_or(kWorldUp));
  if (!rotation) {
    return Invalid(
        "the target is at the same place, or exactly in the direction of up");
  }
  return SetWorldRotation(transform, *rotation);
}

void RegisterTransformMethods(FunctionRegistry& f, ScriptContext& context) {
  f.Add("Transform:forward", {"self"},
        "Where the entity looks, as a direction in the world.",
        Direction(context, kWorldForward));
  f.Add("Transform:right", {"self"},
        "To the right of the entity, as a direction in the world.",
        Direction(context, Vec3(1, 0, 0)));
  f.Add("Transform:up", {"self"},
        "Above the entity, as a direction in the world.",
        Direction(context, kWorldUp));
  f.Add("Transform:translate", {"self", "offset"},
        "Adds an offset to `position`, which is relative to the parent.",
        [&context](const ComponentRef& self, const Vec3& offset) -> Status {
          MO_ASSIGN_OR_RETURN(const TransformRef transform,
                              TransformOf(context, self));
          return transform.Set("position", (*transform).position + offset);
        });
  f.Add("Transform:rotate", {"self", "axis", "degrees"},
        "Turns the entity around one of its own directions. Vec3.up turns it "
        "to its left.",
        [&context](const ComponentRef& self, const Vec3& axis,
                   float degrees) -> Status {
          MO_ASSIGN_OR_RETURN(const TransformRef transform,
                              TransformOf(context, self));
          if (!(glm::length(axis) > 0)) {
            return Invalid("the axis must not be zero");
          }
          const Quat turn =
              glm::angleAxis(glm::radians(degrees), glm::normalize(axis));
          return transform.Set("rotation",
                               glm::normalize((*transform).rotation * turn));
        });
  f.Add("Transform:look_at", {"self", "target", "up"},
        "Turns the entity to look at a position in the world or at another "
        "entity. `up` says where its top points, as far as possible, and is "
        "Vec3.up if left out.",
        [&context](const ComponentRef& self, const ScriptValue& target,
                   const std::optional<Vec3>& up) {
          return LookAt(context, self, target, up);
        });
}

}  // namespace

void RegisterSceneFunctions(FunctionRegistry& functions,
                            ScriptContext& context) {
  RegisterScene(functions, context);
  RegisterEntityBasics(functions, context);
  RegisterEntityComponents(functions, context);
  RegisterHierarchy(functions, context);
  RegisterTags(functions, context);
  RegisterComponentFields(functions, context);
  RegisterTransformProperties(functions, context);
  RegisterTransformMethods(functions, context);
}

}  // namespace moengine
