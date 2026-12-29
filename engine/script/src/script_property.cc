#include "moengine/script/script_property.h"

#include <cstdint>
#include <format>
#include <utility>
#include <variant>

#include "component_fields.h"
#include "moengine/core/math.h"
#include "moengine/reflect/fields.h"
#include "moengine/reflect/references.h"
#include "moengine/reflect/suggest.h"
#include "moengine/script/function_registry.h"

namespace moengine {
namespace {

template <typename T>
struct Holder {
  T value = {};
};

template <typename T>
void AddHolder(TypeRegistry& types, std::string_view name) {
  types.Component<Holder<T>>(name).Field("value", &Holder<T>::value);
}

Status Invalid(std::string message) {
  return Status(StatusCode::kInvalidArgument, std::move(message));
}

// What is inside of {"entity": ...} or {"asset": ...}.
StatusOr<Json> Unwrap(const Json& json, const std::string& type) {
  if (json.is_null()) return json;
  if (!json.is_object() || json.size() != 1 || !json.contains(type)) {
    return Invalid(std::format("expected null or {{\"{}\": ...}}", type));
  }
  return json[type];
}

template <typename T>
Status ReadPart(const std::string& name, const ScriptValue& value, T& part) {
  std::optional<T> converted = ScriptType<T>::From(value);
  if (!converted) {
    return Invalid(std::format("{} must be of type {}, not {}", name,
                               ScriptType<T>::Name(), TypeNameOf(value)));
  }
  part = *std::move(converted);
  return OkStatus();
}

}  // namespace

ScriptPropertyTypes::ScriptPropertyTypes() {
  AddHolder<bool>(types_, "bool");
  AddHolder<int32_t>(types_, "int");
  AddHolder<float>(types_, "float");
  AddHolder<std::string>(types_, "string");
  AddHolder<Vec2>(types_, "vec2");
  AddHolder<Vec3>(types_, "vec3");
  AddHolder<Vec4>(types_, "vec4");
  AddHolder<Color>(types_, "color");
  AddHolder<EntityId>(types_, "entity");
  AddHolder<AssetRef>(types_, "asset");
}

StatusOr<const StructInfo*> ScriptPropertyTypes::FindType(
    std::string_view name) const {
  const auto it = types_.components().find(name);
  if (it != types_.components().end()) return it->second;
  std::vector<std::string_view> names;
  names.reserve(types_.components().size());
  for (const auto& [known, info] : types_.components()) names.push_back(known);
  return Invalid(
      std::format("there is no type \"{}\"{}", name, DidYouMean(name, names)));
}

StatusOr<std::vector<ScriptProperty>> ScriptPropertyTypes::Parse(
    const ScriptValue& declaration, const ScriptContext& context) const {
  std::vector<ScriptProperty> properties;
  if (declaration.is_nil()) return properties;
  const auto* const table = std::get_if<ScriptTable>(&declaration);
  if (!table) {
    return Invalid("`properties` must be a table with names");
  }
  properties.reserve(table->fields.size());
  for (const auto& [name, value] : table->fields) {
    const auto* const one = std::get_if<ScriptTable>(&value);
    if (!one) {
      return Invalid(std::format(
          "property {} must be a table such as {{ type = \"float\" }}", name));
    }
    StatusOr<ScriptProperty> property = ParseOne(name, *one, context);
    if (!property.ok()) {
      return property.status().WithContext("property " + name);
    }
    properties.push_back(*std::move(property));
  }
  return properties;
}

StatusOr<ScriptProperty> ScriptPropertyTypes::ParseOne(
    const std::string& name, const ScriptTable& declaration,
    const ScriptContext& context) const {
  ScriptProperty property{.name = name};
  if (name == "entity") return Invalid("this name is taken by the engine");
  const ScriptValue* default_value = nullptr;
  for (const auto& [key, value] : declaration.fields) {
    if (key == "type") {
      MO_RETURN_IF_ERROR(ReadPart(key, value, property.type));
    } else if (key == "doc") {
      MO_RETURN_IF_ERROR(ReadPart(key, value, property.doc));
    } else if (key == "min") {
      MO_RETURN_IF_ERROR(ReadPart(key, value, property.min.emplace()));
    } else if (key == "max") {
      MO_RETURN_IF_ERROR(ReadPart(key, value, property.max.emplace()));
    } else if (key == "default") {
      default_value = &value;
    } else {
      constexpr auto kKeys = std::to_array<std::string_view>(
          {"type", "doc", "min", "max", "default"});
      return Invalid(
          std::format("unknown key \"{}\"{}", key, DidYouMean(key, kKeys)));
    }
  }
  if (property.type.empty()) return Invalid("`type` is missing");
  MO_ASSIGN_OR_RETURN(const StructInfo* const type, FindType(property.type));
  const TypeKind kind = type->fields[0].type->kind;
  if ((property.min || property.max) && kind != TypeKind::kInt &&
      kind != TypeKind::kFloat) {
    return Invalid("only numbers can have `min` and `max`");
  }
  if (default_value) {
    StatusOr<ScriptValue> converted =
        FromScript(property, *default_value, context);
    if (!converted.ok()) return converted.status().WithContext("default");
    property.default_value = *std::move(converted);
    return property;
  }
  // Zero, false, empty or nil.
  const StructInfo::Object object = type->make();
  const FieldInfo& field = type->fields[0];
  if (kind != TypeKind::kEntity) {
    property.default_value =
        ReadField(*field.type, field.AddressIn(object.get()), *context.scene);
  }
  return property;
}

StatusOr<ScriptValue> ScriptPropertyTypes::Convert(
    const ScriptProperty& property, const Json& json,
    const Scene& scene) const {
  MO_ASSIGN_OR_RETURN(const StructInfo* const type, FindType(property.type));
  const FieldInfo& field = type->fields[0];
  const StructInfo::Object object = type->make();
  MO_RETURN_IF_ERROR(SetField(*type, field.name, json, object.get()));
  ScriptValue value =
      ReadField(*field.type, field.AddressIn(object.get()), scene);
  if (const std::optional<double> number = ScriptType<double>::From(value)) {
    if (property.min && *number < *property.min) {
      return Invalid(std::format("must be at least {}", *property.min));
    }
    if (property.max && *number > *property.max) {
      return Invalid(std::format("must be at most {}", *property.max));
    }
  }
  return value;
}

StatusOr<ScriptValue> ScriptPropertyTypes::FromJson(
    const ScriptProperty& property, const Json& json,
    const Scene& scene) const {
  if (property.type != "entity" && property.type != "asset") {
    return Convert(property, json, scene);
  }
  MO_ASSIGN_OR_RETURN(const Json inside, Unwrap(json, property.type));
  return Convert(property, inside, scene);
}

StatusOr<ScriptValue> ScriptPropertyTypes::FromScript(
    const ScriptProperty& property, const ScriptValue& value,
    const ScriptContext& context) const {
  MO_ASSIGN_OR_RETURN(const StructInfo* const type, FindType(property.type));
  MO_ASSIGN_OR_RETURN(const Json json,
                      FieldToJson(*type->fields[0].type, value, context));
  return Convert(property, json, *context.scene);
}

}  // namespace moengine
