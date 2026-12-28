#include "moengine/scene/scene_file.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>

#include "moengine/core/json.h"
#include "moengine/reflect/fields.h"
#include "moengine/reflect/references.h"

namespace moengine {
namespace {

constexpr const char* kSceneFormat = "moengine.scene";
constexpr const char* kPrefabFormat = "moengine.prefab";
constexpr int kVersion = 1;

Status Invalid(const std::string& message) {
  return Status(StatusCode::kInvalidArgument, message);
}

StatusOr<std::string> ReadText(const Json& object, const char* key) {
  const auto it = object.find(key);
  if (it == object.end() || !it->is_string()) {
    return Invalid("\"" + std::string(key) + "\" must be a string");
  }
  return it->get<std::string>();
}

StatusOr<int> ReadVersion(const Json& value) {
  // A negative number is never unsigned in Json.
  if (!value.is_number_unsigned() || value.get<uint64_t>() < 1 ||
      value.get<uint64_t>() > uint64_t{std::numeric_limits<int>::max()}) {
    return Invalid("a version must be a whole number from 1");
  }
  return value.get<int>();
}

Status CheckKeys(const Json& object, const std::set<std::string>& allowed) {
  for (const auto& [key, value] : object.items()) {
    if (!allowed.contains(key)) return Invalid("unknown key \"" + key + "\"");
  }
  return OkStatus();
}

// Whether `source` is an entity of the prefab other than its root.
bool HasPart(const PrefabInstance& instance, EntityId source) {
  if (!instance.prefab) return false;
  const StatusOr<Entity> entity = instance.prefab->scene->FindById(source);
  return entity.ok() && *entity != instance.prefab->root;
}

Status TooManyInPrefab() {
  return Status(StatusCode::kResourceExhausted,
                "a prefab can have at most " +
                    std::to_string(kMaxPrefabEntities) + " entities");
}

std::string PrefabText(const AssetRef& asset) {
  return "prefab \"" + (asset.path.empty() ? asset.id.ToString() : asset.path) +
         "\"";
}

}  // namespace

class SceneReader {
 public:
  SceneReader(const ComponentRegistry& components, PrefabLibrary* prefabs,
              std::string_view format)
      : components_(components),
        prefabs_(prefabs),
        format_(format),
        scene_(std::make_unique<Scene>(components)) {}

  StatusOr<LoadedScene> Read(const Json& root) {
    MO_RETURN_IF_ERROR(ReadHeader(root));
    const Json& entities = root["entities"];
    MO_RETURN_IF_ERROR(CreateEntities(entities));
    for (size_t i = 0; i < entities.size(); ++i) {
      if (const Status status = ReadContent(entities[i], entities_[i]);
          !status.ok()) {
        return status.WithContext(Describe(entities[i], i));
      }
    }
    CheckReferences();
    return LoadedScene{.scene = std::move(scene_),
                       .warnings = std::move(warnings_)};
  }

 private:
  struct Header {
    EntityId id;
    Name name;
    EntityId parent;  // Nil for a root.
    // For children of a part of an instance: `parent` is the instance, and this
    // is the part's ID in the prefab. Otherwise nil.
    EntityId parent_in_prefab;
    AssetRef prefab;  // Nil unless this is an instance.
  };

  static std::string Describe(const Json& entity, size_t index) {
    std::string result = "entities[" + std::to_string(index) + "]";
    if (entity.is_object() && entity.contains("name") &&
        entity["name"].is_string()) {
      result += " \"" + entity["name"].get<std::string>() + "\"";
    }
    return result;
  }

  // Reports each problem once.
  void Warn(std::string message) {
    if (warned_.insert(message).second) warnings_.push_back(std::move(message));
  }

  Status ReadHeader(const Json& root) {
    const std::string kind = format_ == kPrefabFormat ? "prefab" : "scene";
    if (!root.is_object()) return Invalid("not a " + kind);
    MO_ASSIGN_OR_RETURN(const std::string format, ReadText(root, "format"));
    if (format != format_) {
      return Invalid("not a " + kind + ", but " + format);
    }
    if (!root.contains("version")) return Invalid("\"version\" is missing");
    MO_ASSIGN_OR_RETURN(const int version, ReadVersion(root["version"]));
    if (version > kVersion) {
      return Status(StatusCode::kFailedPrecondition,
                    "saved by a newer engine, in format version " +
                        std::to_string(version));
    }
    MO_RETURN_IF_ERROR(CheckKeys(
        root, {"component_versions", "entities", "format", "version"}));
    if (!root.contains("entities") || !root["entities"].is_array()) {
      return Invalid("\"entities\" must be a list");
    }
    if (!root.contains("component_versions")) return OkStatus();
    const Json& versions = root["component_versions"];
    if (!versions.is_object()) {
      return Invalid("\"component_versions\" must be an object");
    }
    for (const auto& [name, value] : versions.items()) {
      const StatusOr<int> number = ReadVersion(value);
      if (!number.ok()) return number.status().WithContext(name);
      versions_[name] = *number;
    }
    return OkStatus();
  }

  int VersionOf(const std::string& component) const {
    const auto it = versions_.find(component);
    return it == versions_.end() ? 1 : it->second;
  }

  // ---- First pass: entities and hierarchy -------------------------------

  // Creates all entities, without their components, in an order that puts
  // parents first. Siblings keep the order of the file.
  Status CreateEntities(const Json& entities) {
    std::vector<Header> headers;
    headers.reserve(entities.size());
    std::unordered_map<EntityId, size_t> indices;
    for (size_t i = 0; i < entities.size(); ++i) {
      StatusOr<Header> header = ReadEntityHeader(entities[i]);
      if (!header.ok()) {
        return header.status().WithContext(Describe(entities[i], i));
      }
      if (!indices.emplace(header->id, i).second) {
        return Invalid(Describe(entities[i], i) + ": repeats the ID " +
                       header->id.ToString());
      }
      headers.push_back(*std::move(header));
    }

    std::vector<std::vector<size_t>> children(entities.size());
    std::vector<size_t> remaining;
    for (size_t i = headers.size(); i-- > 0;) {
      if (headers[i].parent.is_nil()) {
        remaining.push_back(i);
        continue;
      }
      const auto parent = indices.find(headers[i].parent);
      if (parent == indices.end()) {
        return Invalid(Describe(entities[i], i) + ": there is no parent " +
                       headers[i].parent.ToString());
      }
      children[parent->second].push_back(i);
    }

    // The lists are in reverse, so taking from the end restores the order.
    entities_.assign(entities.size(), kNullEntity);
    size_t created = 0;
    while (!remaining.empty()) {
      const size_t index = remaining.back();
      remaining.pop_back();
      const Header& header = headers[index];
      const Entity parent = header.parent.is_nil()
                                ? kNullEntity
                                : entities_[indices.at(header.parent)];
      StatusOr<Entity> entity = CreateEntity(entities[index], header, parent);
      if (!entity.ok()) {
        return entity.status().WithContext(Describe(entities[index], index));
      }
      entities_[index] = *entity;
      ++created;
      remaining.insert(remaining.end(), children[index].begin(),
                       children[index].end());
    }
    if (created < entities.size()) {
      // Whatever cannot be reached from a root is below itself.
      for (size_t i = 0; i < entities.size(); ++i) {
        if (entities_[i] == kNullEntity) {
          return Invalid(Describe(entities[i], i) + ": is part of a cycle");
        }
      }
    }
    return OkStatus();
  }

  StatusOr<Header> ReadEntityHeader(const Json& entity) const {
    if (!entity.is_object()) return Invalid("must be an object");
    std::set<std::string> keys = {"components", "id",   "name",
                                  "parent",     "tags", "parent_in_prefab"};
    if (entity.contains("prefab")) {
      keys.insert({"overrides", "prefab", "removed", "removed_components"});
    }
    MO_RETURN_IF_ERROR(CheckKeys(entity, keys));
    Header header;
    MO_ASSIGN_OR_RETURN(const std::string id, ReadText(entity, "id"));
    MO_ASSIGN_OR_RETURN(header.id, EntityId::Parse(id));
    if (header.id.is_nil()) return Invalid("an entity needs an ID");
    MO_ASSIGN_OR_RETURN(header.name.name, ReadText(entity, "name"));
    MO_RETURN_IF_ERROR(ReadTags(entity, header.name));
    if (entity.contains("parent") && !entity["parent"].is_null()) {
      MO_ASSIGN_OR_RETURN(const std::string parent, ReadText(entity, "parent"));
      MO_ASSIGN_OR_RETURN(header.parent, EntityId::Parse(parent));
    }
    if (entity.contains("parent_in_prefab")) {
      MO_ASSIGN_OR_RETURN(const std::string part,
                          ReadText(entity, "parent_in_prefab"));
      MO_ASSIGN_OR_RETURN(header.parent_in_prefab, EntityId::Parse(part));
    }
    if (entity.contains("prefab")) {
      const StatusOr<AssetRef> prefab = AssetRefFromJson(entity["prefab"]);
      if (!prefab.ok()) return prefab.status().WithContext("prefab");
      if (prefab->id.is_nil()) return Invalid("\"prefab\" needs an ID");
      header.prefab = *prefab;
    }
    return header;
  }

  Status ReadTags(const Json& json, Name& name) const {
    if (!json.contains("tags")) return OkStatus();
    return SetField(*components_.types().Find<Name>(), "tags", json["tags"],
                    &name);
  }

  StatusOr<Entity> CreateEntity(const Json& json, const Header& header,
                                Entity parent) {
    bool is_part_missing = false;
    if (!header.parent_in_prefab.is_nil()) {
      if (parent == kNullEntity || !scene_->TryGetInstance(parent)) {
        return Invalid(
            "\"parent_in_prefab\" needs a parent that is a prefab instance");
      }
      const Entity part = scene_->FindMember(parent, header.parent_in_prefab);
      if (part == kNullEntity || part == parent) {
        is_part_missing = true;
        Warn("\"" + header.name.name + "\": the prefab has no entity " +
             header.parent_in_prefab.ToString() +
             " to be its parent; using the root of the instance");
      } else {
        parent = part;
      }
    }
    Entity entity = kNullEntity;
    if (header.prefab.id.is_nil()) {
      MO_ASSIGN_OR_RETURN(
          entity, scene_->CreateWithId(header.id, header.name.name, parent));
    } else {
      MO_ASSIGN_OR_RETURN(entity, CreateInstance(json, header, parent));
    }
    // Without tags of its own, an instance has those of the prefab.
    if (json.contains("tags")) scene_->Set<Name>(entity, header.name);
    if (is_part_missing) {
      scene_->storage_.emplace<Scene::MissingParent>(
          entity, Scene::MissingParent{header.parent_in_prefab});
    }
    return entity;
  }

  StatusOr<Entity> CreateInstance(const Json& json, const Header& header,
                                  Entity parent) {
    const std::string text = PrefabText(header.prefab);
    const StatusOr<std::shared_ptr<const Prefab>> prefab =
        prefabs_ ? prefabs_->Load(header.prefab)
                 : Status(StatusCode::kNotFound, "prefabs are not available");
    if (!prefab.ok()) {
      // A scene must stay usable, but an invalid prefab may not spread.
      if (format_ == kPrefabFormat &&
          prefab.status().code() != StatusCode::kNotFound) {
        return prefab.status().WithContext(text);
      }
      Warn(text + ": " + prefab.status().ToString());
      MO_ASSIGN_OR_RETURN(
          const Entity entity,
          scene_->CreateWithId(header.id, header.name.name, parent));
      scene_->storage_.emplace<PrefabInstance>(
          entity, PrefabInstance{.asset = header.prefab});
      scene_->storage_.emplace<PrefabMember>(entity,
                                             PrefabMember{.root = entity});
      return entity;
    }
    for (const std::string& warning : (*prefab)->warnings) {
      std::string message = text;
      message.append(": ").append(warning);
      Warn(std::move(message));
    }
    if (format_ == kPrefabFormat &&
        scene_->size() + (*prefab)->scene->size() > kMaxPrefabEntities) {
      return TooManyInPrefab();
    }
    MO_ASSIGN_OR_RETURN(const Entity entity,
                        scene_->Instantiate(*prefab, header.prefab, header.id,
                                            header.name.name, parent));
    // Before the children, which could otherwise be added below removed parts.
    MO_RETURN_IF_ERROR(RemoveParts(json, entity));
    return entity;
  }

  // Applies the list of removed parts, and keeps those that are not known.
  Status RemoveParts(const Json& json, Entity root) {
    if (!json.contains("removed")) return OkStatus();
    std::set<std::string> kept;
    MO_ASSIGN_OR_RETURN(const std::vector<std::string> ids,
                        ReadList(json, "removed"));
    for (const std::string& text : ids) {
      const StatusOr<EntityId> id = EntityId::Parse(text);
      if (!id.ok()) return id.status().WithContext("removed");
      if (!HasPart(*scene_->TryGetInstance(root), *id)) {
        kept.insert(id->ToString());
        continue;
      }
      const Entity part = scene_->FindMember(root, *id);
      if (part != kNullEntity) scene_->Destroy(part);
    }
    if (!kept.empty()) InstanceOf(root).kept["removed"] = kept;
    return OkStatus();
  }

  static StatusOr<std::vector<std::string>> ReadList(const Json& json,
                                                     const char* key) {
    const Json& list = json[key];
    if (!list.is_array() ||
        !std::all_of(list.begin(), list.end(),
                     [](const Json& item) { return item.is_string(); })) {
      return Invalid("\"" + std::string(key) + "\" must be a list of strings");
    }
    return list.get<std::vector<std::string>>();
  }

  PrefabInstance& InstanceOf(Entity root) {
    return scene_->storage_.get<PrefabInstance>(root);
  }

  // ---- Second pass: components ------------------------------------------

  Status ReadContent(const Json& json, Entity entity) {
    const PrefabInstance* const instance = scene_->TryGetInstance(entity);
    if (!instance) return ReadComponents(json, entity);
    if (!instance->prefab) return KeepInstance(json, entity);

    MO_RETURN_IF_ERROR(ReadComponents(json, entity));
    MO_RETURN_IF_ERROR(RemoveComponents(json, entity));
    if (!json.contains("overrides")) return OkStatus();
    if (!json["overrides"].is_object()) {
      return Invalid("\"overrides\" must be an object");
    }
    for (const auto& [text, part] : json["overrides"].items()) {
      if (const Status status = ReadOverride(text, part, entity);
          !status.ok()) {
        return status.WithContext("overrides of " + text);
      }
    }
    return OkStatus();
  }

  // Reads what an instance changes in the part `text` of its prefab.
  Status ReadOverride(const std::string& text, const Json& part, Entity root) {
    MO_ASSIGN_OR_RETURN(const EntityId id, EntityId::Parse(text));
    if (!part.is_object()) return Invalid("must be an object");
    MO_RETURN_IF_ERROR(
        CheckKeys(part, {"components", "name", "removed_components", "tags"}));
    if (!HasPart(*scene_->TryGetInstance(root), id)) {
      Warn("\"" + scene_->TryGet<Name>(root)->name +
           "\": kept, but without effect: overrides of " + id.ToString() +
           ", which the prefab does not have");
      MO_ASSIGN_OR_RETURN(InstanceOf(root).kept["overrides"][id.ToString()],
                          KeepPart(part, root));
      return OkStatus();
    }
    const Entity entity = scene_->FindMember(root, id);
    if (entity == kNullEntity) return OkStatus();  // Removed as well.
    Name name = *scene_->TryGet<Name>(entity);
    if (part.contains("name")) {
      MO_ASSIGN_OR_RETURN(name.name, ReadText(part, "name"));
    }
    MO_RETURN_IF_ERROR(ReadTags(part, name));
    scene_->Set<Name>(entity, std::move(name));
    MO_RETURN_IF_ERROR(ReadComponents(part, entity));
    return RemoveComponents(part, entity);
  }

  // Adds components, or changes fields of those that a prefab brought.
  Status ReadComponents(const Json& json, Entity entity) {
    if (!json.contains("components")) return OkStatus();
    const Json& components = json["components"];
    if (!components.is_object()) {
      return Invalid("\"components\" must be an object");
    }
    Scene::UnknownComponents unknown = scene_->Unknown(entity);
    for (const auto& [name, data] : components.items()) {
      const StatusOr<const StructInfo*> type =
          components_.types().FindComponent(name);
      if (!type.ok()) {
        Warn("kept, but without effect: " + type.status().message());
        unknown[name] = {.version = VersionOf(name), .data = data};
        continue;
      }
      if (*type == components_.types().Find<Name>()) {
        return Invalid(R"(use "name" and "tags" instead of a Name component)");
      }
      MO_ASSIGN_OR_RETURN(const Json fields,
                          MigrateFields(**type, VersionOf(name), data));
      constexpr auto kMayBeMissing = Scene::References::kMayBeMissing;
      MO_RETURN_IF_ERROR(
          scene_->HasComponent(entity, **type)
              ? scene_->SetComponent(entity, **type, fields, kMayBeMissing)
              : scene_->AddComponent(entity, **type, fields, kMayBeMissing));
    }
    if (!unknown.empty()) scene_->SetUnknown(entity, std::move(unknown));
    return OkStatus();
  }

  Status RemoveComponents(const Json& json, Entity entity) {
    if (!json.contains("removed_components")) return OkStatus();
    MO_ASSIGN_OR_RETURN(const std::vector<std::string> names,
                        ReadList(json, "removed_components"));
    for (const std::string& name : names) {
      const StatusOr<const StructInfo*> type =
          components_.types().FindComponent(name);
      if (!type.ok()) {
        Scene::UnknownComponents unknown = scene_->Unknown(entity);
        if (unknown.erase(name) > 0) {
          scene_->SetUnknown(entity, std::move(unknown));
        }
      } else if (scene_->HasComponent(entity, **type)) {
        MO_RETURN_IF_ERROR(scene_->RemoveComponent(entity, **type));
      }
    }
    return OkStatus();
  }

  // ---- Data without an entity -------------------------------------------

  // Keeps everything about an instance whose prefab could not be loaded.
  Status KeepInstance(const Json& json, Entity root) {
    Json own = Json::object();
    for (const char* const key : {"components", "removed_components", "tags"}) {
      if (json.contains(key)) own[key] = json[key];
    }
    MO_ASSIGN_OR_RETURN(Json kept, KeepPart(own, root));
    if (json.contains("overrides")) {
      if (!json["overrides"].is_object()) {
        return Invalid("\"overrides\" must be an object");
      }
      for (const auto& [text, part] : json["overrides"].items()) {
        const StatusOr<EntityId> id = EntityId::Parse(text);
        if (!id.ok()) return id.status().WithContext("overrides");
        if (!part.is_object()) return Invalid("overrides must be objects");
        MO_ASSIGN_OR_RETURN(kept["overrides"][id->ToString()],
                            KeepPart(part, root));
      }
    }
    // Children appear at the right place if at least this has an effect.
    if (kept.contains("components") &&
        kept["components"].contains("Transform")) {
      MO_RETURN_IF_ERROR(
          scene_->SetComponent(root, *components_.types().Find<Transform>(),
                               kept["components"]["Transform"]));
    }
    PrefabInstance& instance = InstanceOf(root);
    if (json.contains("removed")) {
      MO_ASSIGN_OR_RETURN(const std::vector<std::string> ids,
                          ReadList(json, "removed"));
      std::set<std::string> removed;
      for (const std::string& text : ids) {
        const StatusOr<EntityId> id = EntityId::Parse(text);
        if (!id.ok()) return id.status().WithContext("removed");
        removed.insert(id->ToString());
      }
      if (!removed.empty()) kept["removed"] = removed;
    }
    instance.kept = std::move(kept);
    return OkStatus();
  }

  // Upgrades the components in overrides that cannot be applied, so that they
  // match the versions that the scene is saved with.
  StatusOr<Json> KeepPart(Json part, Entity root) {
    if (part.contains("removed_components")) {
      MO_RETURN_IF_ERROR(ReadList(part, "removed_components").status());
    }
    if (!part.contains("components")) return part;
    if (!part["components"].is_object()) {
      return Invalid("\"components\" must be an object");
    }
    std::map<std::string, int>& versions = InstanceOf(root).kept_versions;
    for (auto& [name, data] : part["components"].items()) {
      const StatusOr<const StructInfo*> type =
          components_.types().FindComponent(name);
      if (!type.ok()) {
        versions[name] = VersionOf(name);
        continue;
      }
      MO_ASSIGN_OR_RETURN(data,
                          MigrateFields(**type, VersionOf(name), Json(data)));
      versions[name] = (*type)->version;
    }
    return part;
  }

  // A missing reference is not an error: the entity may have been destroyed
  // after another one referred to it, and such a scene can be saved.
  void CheckReferences() {
    const std::vector<Entity> entities = scene_->InOrder();
    for (const auto& [name, type] : components_.types().components()) {
      for (const Entity entity : entities) {
        const void* const component = scene_->TryGetRaw(entity, *type);
        if (!component) continue;
        const StructInfo::Object copy = type->clone(component);
        const Status status = scene_->CheckReferences(*type, copy.get());
        if (status.ok()) continue;
        Warn("\"" + scene_->TryGet<Name>(entity)->name +
             "\": " + status.message());
      }
    }
  }

  const ComponentRegistry& components_;
  PrefabLibrary* const prefabs_;
  const std::string_view format_;
  std::unique_ptr<Scene> scene_;
  std::vector<Entity> entities_;  // By position in the file.
  std::map<std::string, int> versions_;
  std::vector<std::string> warnings_;
  std::set<std::string> warned_;
};

class SceneWriter {
 public:
  explicit SceneWriter(const Scene& scene)
      : scene_(scene), types_(scene.components().types()) {}

  StatusOr<std::string> Write(const char* format) {
    Json entities = Json::array();
    for (const Entity entity : scene_.InOrder()) {
      // Parts of an instance are written with its root.
      const PrefabMember* const member = scene_.TryGetMember(entity);
      if (member && member->root != entity) continue;
      StatusOr<Json> json = WriteEntity(entity);
      if (!json.ok()) {
        return json.status().WithContext(
            "\"" + scene_.TryGet<Name>(entity)->name + "\"");
      }
      entities.push_back(*std::move(json));
    }
    Json root = {{"format", format},
                 {"version", kVersion},
                 {"entities", std::move(entities)}};
    for (const auto& [name, version] : versions_) {
      if (version != 1) root["component_versions"][name] = version;
    }
    return WriteJson(root, JsonStyle::kPretty);
  }

 private:
  StatusOr<Json> WriteEntity(Entity entity) {
    const Name& name = *scene_.TryGet<Name>(entity);
    Json json = {{"id", scene_.Id(entity).ToString()}, {"name", name.name}};
    WriteParent(entity, json);

    const PrefabInstance* const instance = scene_.TryGetInstance(entity);
    if (instance) {
      json["prefab"] = AssetRefToJson(instance->asset);
      if (instance->prefab) {
        MO_RETURN_IF_ERROR(WriteParts(entity, *instance, json));
      } else {
        json.update(instance->kept);
      }
      for (const auto& [type_name, version] : instance->kept_versions) {
        MO_RETURN_IF_ERROR(NoteVersion(type_name, version));
      }
      return json;
    }

    if (!name.tags.empty()) json["tags"] = name.tags;
    Json components = Json::object();
    for (const auto& [type_name, type] : types_.components()) {
      const void* const component = scene_.TryGetRaw(entity, *type);
      if (!component || type == types_.Find<Name>()) continue;
      MO_ASSIGN_OR_RETURN(
          Json fields, GetFields(*type, component, FieldSelection::kChanged));
      // Every entity has a Transform, so it need not be mentioned.
      if (fields.empty() && type == types_.Find<Transform>()) continue;
      components[type_name] = std::move(fields);
      MO_RETURN_IF_ERROR(NoteVersion(type_name, type->version));
    }
    for (const auto& [type_name, unknown] : scene_.Unknown(entity)) {
      components[type_name] = unknown.data;
      MO_RETURN_IF_ERROR(NoteVersion(type_name, unknown.version));
    }
    json["components"] = std::move(components);
    return json;
  }

  void WriteParent(Entity entity, Json& json) const {
    const Entity parent = scene_.Parent(entity);
    if (parent == kNullEntity) {
      json["parent"] = nullptr;
      return;
    }
    const PrefabMember* const member = scene_.TryGetMember(parent);
    if (member && member->root != parent) {
      json["parent"] = scene_.Id(member->root).ToString();
      json["parent_in_prefab"] = member->source.ToString();
      return;
    }
    json["parent"] = scene_.Id(parent).ToString();
    if (const auto* const missing =
            scene_.storage_.try_get<Scene::MissingParent>(entity)) {
      json["parent_in_prefab"] = missing->source.ToString();
    }
  }

  // Writes how an instance differs from its prefab.
  Status WriteParts(Entity root, const PrefabInstance& instance, Json& json) {
    const Prefab& prefab = *instance.prefab;
    std::unordered_map<EntityId, EntityId> new_ids;
    const std::vector<Entity> sources = prefab.scene->InOrder();
    for (const Entity source : sources) {
      const EntityId id = prefab.scene->Id(source);
      new_ids.emplace(id, source == prefab.root
                              ? scene_.Id(root)
                              : EntityId::Derive(scene_.Id(root), id));
    }
    Json overrides = instance.kept.value("overrides", Json::object());
    Json removed = instance.kept.value("removed", Json::array());
    for (const Entity source : sources) {
      const EntityId id = prefab.scene->Id(source);
      const Entity copy = scene_.FindMember(root, id);
      if (copy == kNullEntity) {
        // What is below a removed entity need not be mentioned.
        const EntityId parent = prefab.scene->Id(prefab.scene->Parent(source));
        if (scene_.FindMember(root, parent) != kNullEntity) {
          removed.push_back(id.ToString());
        }
        continue;
      }
      MO_ASSIGN_OR_RETURN(
          Json part, WriteDifferences(*prefab.scene, source, copy, new_ids));
      if (copy == root) {
        part.erase("name");  // Every instance has its own.
        json.update(part);
      } else if (!part.empty()) {
        overrides[id.ToString()] = std::move(part);
      }
    }
    if (!overrides.empty()) json["overrides"] = std::move(overrides);
    if (!removed.empty()) {
      std::sort(removed.begin(), removed.end());
      json["removed"] = std::move(removed);
    }
    return OkStatus();
  }

  StatusOr<Json> WriteDifferences(
      const Scene& from, Entity source, Entity copy,
      const std::unordered_map<EntityId, EntityId>& new_ids) {
    Json result = Json::object();
    const Name& source_name = *from.TryGet<Name>(source);
    const Name& name = *scene_.TryGet<Name>(copy);
    if (name.name != source_name.name) result["name"] = name.name;
    if (name.tags != source_name.tags) result["tags"] = name.tags;

    Json components = Json::object();
    Json removed = Json::array();
    for (const auto& [type_name, type] : types_.components()) {
      if (type == types_.Find<Name>()) continue;
      const void* const before = from.TryGetRaw(source, *type);
      const void* const now = scene_.TryGetRaw(copy, *type);
      if (!now) {
        if (before) removed.push_back(type_name);
        continue;
      }
      Json fields;
      if (before) {
        MO_ASSIGN_OR_RETURN(fields, ChangedFields(*type, before, now, new_ids));
        if (fields.empty()) continue;
      } else {
        MO_ASSIGN_OR_RETURN(fields,
                            GetFields(*type, now, FieldSelection::kChanged));
      }
      components[type_name] = std::move(fields);
      MO_RETURN_IF_ERROR(NoteVersion(type_name, type->version));
    }

    const Scene::UnknownComponents& unknown_before = from.Unknown(source);
    const Scene::UnknownComponents& unknown = scene_.Unknown(copy);
    for (const auto& [type_name, component] : unknown) {
      const auto before = unknown_before.find(type_name);
      if (before != unknown_before.end() &&
          before->second.version == component.version &&
          before->second.data == component.data) {
        continue;
      }
      components[type_name] = component.data;
      MO_RETURN_IF_ERROR(NoteVersion(type_name, component.version));
    }
    for (const auto& [type_name, component] : unknown_before) {
      if (!unknown.contains(type_name)) removed.push_back(type_name);
    }
    if (!components.empty()) result["components"] = std::move(components);
    if (!removed.empty()) result["removed_components"] = std::move(removed);
    return result;
  }

  static StatusOr<Json> ChangedFields(
      const StructInfo& type, const void* before, const void* now,
      const std::unordered_map<EntityId, EntityId>& new_ids) {
    // References inside the prefab were changed to lead to the copies.
    const StructInfo::Object expected = type.clone(before);
    VisitEntityRefs(type, expected.get(), [&](EntityId& reference) {
      const auto it = new_ids.find(reference);
      if (it != new_ids.end()) reference = it->second;
    });
    MO_ASSIGN_OR_RETURN(const Json old_fields,
                        GetFields(type, expected.get(), FieldSelection::kAll));
    MO_ASSIGN_OR_RETURN(Json fields,
                        GetFields(type, now, FieldSelection::kAll));
    for (const auto& [name, value] : old_fields.items()) {
      if (fields[name] == value) fields.erase(name);
    }
    return fields;
  }

  // The file has one version for each type.
  Status NoteVersion(const std::string& type_name, int version) {
    if (versions_.emplace(type_name, version).first->second != version) {
      return Status(StatusCode::kFailedPrecondition,
                    type_name + ": is present in different versions");
    }
    return OkStatus();
  }

  const Scene& scene_;
  const TypeRegistry& types_;
  std::map<std::string, int> versions_;
};

StatusOr<LoadedScene> ParseScene(const ComponentRegistry& components,
                                 std::string_view text,
                                 PrefabLibrary* prefabs) {
  MO_ASSIGN_OR_RETURN(const Json root, ParseJson(text));
  return SceneReader(components, prefabs, kSceneFormat).Read(root);
}

StatusOr<Prefab> ParsePrefab(const ComponentRegistry& components,
                             std::string_view text, PrefabLibrary* prefabs) {
  MO_ASSIGN_OR_RETURN(const Json root, ParseJson(text));
  MO_ASSIGN_OR_RETURN(
      LoadedScene loaded,
      SceneReader(components, prefabs, kPrefabFormat).Read(root));
  if (loaded.scene->Roots().size() != 1) {
    return Invalid("a prefab needs exactly one root");
  }
  if (loaded.scene->size() > kMaxPrefabEntities) {
    return TooManyInPrefab();
  }
  Prefab prefab;
  prefab.root = loaded.scene->Roots()[0];
  loaded.scene->ForEach<PrefabInstance>(
      [&](Entity, const PrefabInstance& instance) {
        if (!instance.prefab) return;
        prefab.depth = std::max(prefab.depth, instance.prefab->depth + 1);
      });
  prefab.scene = std::move(loaded.scene);
  prefab.warnings = std::move(loaded.warnings);
  return prefab;
}

StatusOr<std::string> WriteScene(const Scene& scene) {
  return SceneWriter(scene).Write(kSceneFormat);
}

StatusOr<std::string> WritePrefab(const Scene& scene) {
  if (scene.Roots().size() != 1) {
    return Status(StatusCode::kFailedPrecondition,
                  "a prefab needs exactly one root");
  }
  return SceneWriter(scene).Write(kPrefabFormat);
}

}  // namespace moengine
