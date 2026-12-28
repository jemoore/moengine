#include "moengine/scene/scene_file.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>

#include "moengine/core/json.h"
#include "moengine/reflect/fields.h"

namespace moengine {
namespace {

constexpr const char* kFormat = "moengine.scene";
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

}  // namespace

class SceneReader {
 public:
  explicit SceneReader(const ComponentRegistry& components)
      : components_(components), scene_(std::make_unique<Scene>(components)) {}

  StatusOr<LoadedScene> Read(const Json& root) {
    MO_RETURN_IF_ERROR(ReadHeader(root));
    const Json& entities = root["entities"];
    MO_RETURN_IF_ERROR(CreateEntities(entities));
    for (size_t i = 0; i < entities.size(); ++i) {
      if (const Status status = ReadComponents(entities[i], entities_[i]);
          !status.ok()) {
        return status.WithContext(Describe(entities[i], i));
      }
    }
    CheckReferences();
    return LoadedScene{.scene = std::move(scene_),
                       .warnings = std::move(warnings_)};
  }

 private:
  static std::string Describe(const Json& entity, size_t index) {
    std::string result = "entities[" + std::to_string(index) + "]";
    if (entity.is_object() && entity.contains("name") &&
        entity["name"].is_string()) {
      result += " \"" + entity["name"].get<std::string>() + "\"";
    }
    return result;
  }

  Status ReadHeader(const Json& root) {
    if (!root.is_object()) return Invalid("not a scene");
    MO_ASSIGN_OR_RETURN(const std::string format, ReadText(root, "format"));
    if (format != kFormat) return Invalid("not a scene, but " + format);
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

  // Creates all entities, without components, in an order that puts parents
  // first. Siblings keep the order of the file.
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
      Header& header = headers[index];
      const Entity parent = header.parent.is_nil()
                                ? kNullEntity
                                : entities_[indices.at(header.parent)];
      MO_ASSIGN_OR_RETURN(
          entities_[index],
          scene_->CreateWithId(header.id, header.name.name, parent));
      scene_->Set<Name>(entities_[index], std::move(header.name));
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

  struct Header {
    EntityId id;
    Name name;
    EntityId parent;  // Nil for a root.
  };

  StatusOr<Header> ReadEntityHeader(const Json& entity) const {
    if (!entity.is_object()) return Invalid("must be an object");
    MO_RETURN_IF_ERROR(
        CheckKeys(entity, {"components", "id", "name", "parent", "tags"}));
    Header header;
    MO_ASSIGN_OR_RETURN(const std::string id, ReadText(entity, "id"));
    MO_ASSIGN_OR_RETURN(header.id, EntityId::Parse(id));
    if (header.id.is_nil()) return Invalid("an entity needs an ID");
    MO_ASSIGN_OR_RETURN(header.name.name, ReadText(entity, "name"));
    if (entity.contains("tags")) {
      MO_RETURN_IF_ERROR(SetField(*components_.types().Find<Name>(), "tags",
                                  entity["tags"], &header.name));
    }
    if (entity.contains("parent") && !entity["parent"].is_null()) {
      MO_ASSIGN_OR_RETURN(const std::string parent, ReadText(entity, "parent"));
      MO_ASSIGN_OR_RETURN(header.parent, EntityId::Parse(parent));
    }
    return header;
  }

  Status ReadComponents(const Json& json, Entity entity) {
    if (!json.contains("components")) return OkStatus();
    const Json& components = json["components"];
    if (!components.is_object()) {
      return Invalid("\"components\" must be an object");
    }
    Scene::UnknownComponents unknown;
    for (const auto& [name, data] : components.items()) {
      const auto it = versions_.find(name);
      const int version = it == versions_.end() ? 1 : it->second;
      const StatusOr<const StructInfo*> type =
          components_.types().FindComponent(name);
      if (!type.ok()) {
        if (warned_.insert(name).second) {
          warnings_.push_back("kept, but without effect: " +
                              type.status().message());
        }
        unknown[name] = {.version = version, .data = data};
        continue;
      }
      if (*type == components_.types().Find<Name>()) {
        return Invalid(R"(use "name" and "tags" instead of a Name component)");
      }
      MO_ASSIGN_OR_RETURN(const Json fields,
                          MigrateFields(**type, version, data));
      if (*type == components_.types().Find<Transform>()) {
        MO_RETURN_IF_ERROR(scene_->SetComponent(entity, **type, fields));
      } else {
        MO_RETURN_IF_ERROR(scene_->AddComponent(
            entity, **type, fields, Scene::References::kMayBeMissing));
      }
    }
    if (!unknown.empty()) scene_->SetUnknown(entity, std::move(unknown));
    return OkStatus();
  }

  // A missing reference is not an error: the entity may have been destroyed
  // after another one referred to it, and such a scene can be saved.
  void CheckReferences() {
    for (const auto& [name, type] : components_.types().components()) {
      for (const Entity entity : entities_) {
        const void* const component = scene_->TryGetRaw(entity, *type);
        if (!component) continue;
        const StructInfo::Object copy = type->clone(component);
        const Status status = scene_->CheckReferences(*type, copy.get());
        if (status.ok()) continue;
        warnings_.push_back("\"" + scene_->TryGet<Name>(entity)->name +
                            "\": " + status.message());
      }
    }
  }

  const ComponentRegistry& components_;
  std::unique_ptr<Scene> scene_;
  std::vector<Entity> entities_;  // By position in the file.
  std::map<std::string, int> versions_;
  std::vector<std::string> warnings_;
  std::set<std::string> warned_;  // Unknown components already reported.
};

StatusOr<LoadedScene> ParseScene(const ComponentRegistry& components,
                                 std::string_view text) {
  MO_ASSIGN_OR_RETURN(const Json root, ParseJson(text));
  return SceneReader(components).Read(root);
}

StatusOr<std::string> WriteScene(const Scene& scene) {
  const TypeRegistry& types = scene.components().types();
  Json versions = Json::object();
  std::map<std::string, int> unknown_versions;
  Json entities = Json::array();
  for (const Entity entity : scene.InOrder()) {
    const Name& name = *scene.TryGet<Name>(entity);
    Json components = Json::object();
    for (const auto& [type_name, type] : types.components()) {
      if (type == types.Find<Name>()) continue;
      const void* const component = scene.TryGetRaw(entity, *type);
      if (!component) continue;
      StatusOr<Json> fields =
          GetFields(*type, component, FieldSelection::kChanged);
      if (!fields.ok()) {
        return fields.status().WithContext("\"" + name.name + "\"");
      }
      // Every entity has a Transform, so it need not be mentioned.
      if (fields->empty() && type == types.Find<Transform>()) continue;
      components[type_name] = *std::move(fields);
      if (type->version != 1) versions[type_name] = type->version;
    }
    for (const auto& [type_name, unknown] : scene.Unknown(entity)) {
      const auto [it, is_new] =
          unknown_versions.emplace(type_name, unknown.version);
      if (it->second != unknown.version) {
        return Status(StatusCode::kFailedPrecondition,
                      type_name + ": is present in different versions");
      }
      components[type_name] = unknown.data;
      if (unknown.version != 1) versions[type_name] = unknown.version;
    }

    Json json = {{"id", scene.Id(entity).ToString()},
                 {"name", name.name},
                 {"parent", nullptr},
                 {"components", std::move(components)}};
    if (const Entity parent = scene.Parent(entity); parent != kNullEntity) {
      json["parent"] = scene.Id(parent).ToString();
    }
    if (!name.tags.empty()) json["tags"] = name.tags;
    entities.push_back(std::move(json));
  }

  Json root = {{"format", kFormat},
               {"version", kVersion},
               {"entities", std::move(entities)}};
  if (!versions.empty()) root["component_versions"] = std::move(versions);
  return WriteJson(root, JsonStyle::kPretty);
}

}  // namespace moengine
