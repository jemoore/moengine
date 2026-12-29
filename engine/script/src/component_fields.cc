#include "component_fields.h"

#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/reflect/fields.h"
#include "moengine/reflect/references.h"
#include "moengine/reflect/suggest.h"
#include "moengine/script/function_registry.h"

namespace moengine {
namespace {

template <typename T>
const T& As(const void* value) {
  return *static_cast<const T*>(value);
}

// The value as T, or an error that says what was expected.
template <typename T>
StatusOr<T> Expect(const ScriptValue& value) {
  std::optional<T> converted = ScriptType<T>::From(value);
  if (converted) return *std::move(converted);
  return Status(StatusCode::kInvalidArgument,
                std::format("must be of type {}, not {}", ScriptType<T>::Name(),
                            TypeNameOf(value)));
}

StatusOr<Json> AssetToJson(const ScriptValue& value,
                           const ScriptContext& context) {
  if (value.is_nil()) return Json();
  MO_ASSIGN_OR_RETURN(const std::string path, Expect<std::string>(value));
  if (!context.find_asset) {
    return Status(StatusCode::kNotFound, "there are no assets");
  }
  MO_ASSIGN_OR_RETURN(const AssetRef asset, context.find_asset(path));
  return AssetRefToJson(asset);
}

StatusOr<Json> EntityToJson(const ScriptValue& value,
                            const ScriptContext& context) {
  if (value.is_nil()) return Json();
  MO_ASSIGN_OR_RETURN(const Entity entity, Expect<Entity>(value));
  if (!context.scene || !context.scene->IsAlive(entity)) {
    return Status(StatusCode::kFailedPrecondition, "the entity was destroyed");
  }
  return Json(context.scene->Id(entity).ToString());
}

StatusOr<Json> ListToJson(const TypeInfo& type, const ScriptValue& value,
                          const ScriptContext& context) {
  MO_ASSIGN_OR_RETURN(const ScriptList list,
                      Expect<std::vector<ScriptValue>>(value));
  Json json = Json::array();
  for (size_t i = 0; i < list.size(); ++i) {
    StatusOr<Json> element = FieldToJson(*type.element, list[i], context);
    if (!element.ok()) {
      return element.status().WithContext(std::format("[{}]", i + 1));
    }
    json.push_back(*std::move(element));
  }
  return json;
}

// Values in JSON that say what they are, unlike those of ordinary fields.

StatusOr<Json> AnyToJson(const ScriptValue& value,
                         const ScriptContext& context) {
  if (value.is_nil()) return Json();
  if (const auto* const boolean = std::get_if<bool>(&value)) {
    return Json(*boolean);
  }
  if (const auto* const integer = std::get_if<int64_t>(&value)) {
    return Json(*integer);
  }
  if (const auto* const number = std::get_if<double>(&value)) {
    return Json(*number);
  }
  if (const auto* const text = std::get_if<std::string>(&value)) {
    return Json(*text);
  }
  if (const auto* const v2 = std::get_if<Vec2>(&value)) {
    return Json::array({v2->x, v2->y});
  }
  if (const auto* const v3 = std::get_if<Vec3>(&value)) {
    return Json::array({v3->x, v3->y, v3->z});
  }
  if (const auto* const v4 = std::get_if<Vec4>(&value)) {
    return Json::array({v4->x, v4->y, v4->z, v4->w});
  }
  if (const auto* const color = std::get_if<Color>(&value)) {
    return Json::array({color->r, color->g, color->b, color->a});
  }
  if (std::holds_alternative<Entity>(value)) {
    MO_ASSIGN_OR_RETURN(Json id, EntityToJson(value, context));
    return Json{{"entity", std::move(id)}};
  }
  if (const auto* const list = std::get_if<ScriptList>(&value)) {
    Json json = Json::array();
    for (const ScriptValue& element : *list) {
      MO_ASSIGN_OR_RETURN(Json converted, AnyToJson(element, context));
      json.push_back(std::move(converted));
    }
    return json;
  }
  if (const auto* const table = std::get_if<ScriptTable>(&value)) {
    Json json = Json::object();
    for (const auto& [name, field] : table->fields) {
      MO_ASSIGN_OR_RETURN(json[name], AnyToJson(field, context));
    }
    return json;
  }
  return Status(StatusCode::kInvalidArgument,
                std::format("a {} cannot be stored", TypeNameOf(value)));
}

ScriptValue AnyFromJson(const Json& json, const Scene& scene) {
  if (json.is_boolean()) return json.get<bool>();
  // Lua has no whole numbers from 2^63.
  if (json.is_number_integer() &&
      (!json.is_number_unsigned() ||
       std::in_range<int64_t>(json.get<uint64_t>()))) {
    return json.get<int64_t>();
  }
  if (json.is_number()) return json.get<double>();
  if (json.is_string()) return json.get<std::string>();
  if (json.is_array()) {
    ScriptList list;
    list.reserve(json.size());
    for (const Json& element : json) {
      list.push_back(AnyFromJson(element, scene));
    }
    return list;
  }
  if (!json.is_object()) return ScriptValue();
  if (json.size() == 1 && json.contains("entity") &&
      json["entity"].is_string()) {
    const StatusOr<EntityId> id =
        EntityId::Parse(json["entity"].get_ref<const std::string&>());
    const StatusOr<Entity> entity =
        id.ok() ? scene.FindById(*id) : StatusOr<Entity>(id.status());
    return entity.ok() ? ScriptValue(*entity) : ScriptValue();
  }
  ScriptTable table;
  for (const auto& [name, value] : json.items()) {
    table.Set(name, AnyFromJson(value, scene));
  }
  return table;
}

}  // namespace

ScriptValue ReadField(const TypeInfo& type, const void* value,
                      const Scene& scene) {
  switch (type.kind) {
    case TypeKind::kBool:
      return As<bool>(value);
    case TypeKind::kInt:
      return type.load_int(value);
    case TypeKind::kFloat:
      return static_cast<double>(As<float>(value));
    case TypeKind::kString:
      return As<std::string>(value);
    case TypeKind::kEnum: {
      const int64_t number = type.load_int(value);
      for (const auto& [name, enum_value] : type.enum_values) {
        if (enum_value == number) return name;
      }
      return ScriptValue();
    }
    case TypeKind::kVec2:
      return As<Vec2>(value);
    case TypeKind::kVec3:
      return As<Vec3>(value);
    case TypeKind::kVec4:
      return As<Vec4>(value);
    case TypeKind::kQuat:
      return As<Quat>(value);
    case TypeKind::kColor:
      return As<Color>(value);
    case TypeKind::kEntity: {
      const StatusOr<Entity> entity = scene.FindById(As<EntityId>(value));
      return entity.ok() ? ScriptValue(*entity) : ScriptValue();
    }
    case TypeKind::kAsset: {
      const auto& asset = As<AssetRef>(value);
      return asset.id.is_nil() ? ScriptValue() : ScriptValue(asset.path);
    }
    case TypeKind::kJson:
      return AnyFromJson(As<Json>(value), scene);
    case TypeKind::kList: {
      ScriptList list;
      const size_t size = type.list_size(value);
      list.reserve(size);
      for (size_t i = 0; i < size; ++i) {
        list.push_back(ReadField(*type.element, type.list_at(value, i), scene));
      }
      return list;
    }
    case TypeKind::kOptional: {
      const void* const element = type.optional_get(value);
      return element ? ReadField(*type.element, element, scene) : ScriptValue();
    }
    case TypeKind::kStruct: {
      ScriptTable table;
      for (const FieldInfo& field : type.structure->fields) {
        table.Set(field.name,
                  ReadField(*field.type, field.AddressIn(value), scene));
      }
      return table;
    }
  }
  return ScriptValue();
}

StatusOr<Json> FieldToJson(const TypeInfo& type, const ScriptValue& value,
                           const ScriptContext& context) {
  switch (type.kind) {
    case TypeKind::kBool: {
      MO_ASSIGN_OR_RETURN(const bool boolean, Expect<bool>(value));
      return Json(boolean);
    }
    case TypeKind::kInt: {
      MO_ASSIGN_OR_RETURN(const int64_t number, Expect<int64_t>(value));
      return Json(number);
    }
    case TypeKind::kFloat: {
      MO_ASSIGN_OR_RETURN(const double number, Expect<double>(value));
      return Json(number);
    }
    case TypeKind::kString:
    case TypeKind::kEnum: {
      MO_ASSIGN_OR_RETURN(std::string text, Expect<std::string>(value));
      return Json(std::move(text));
    }
    case TypeKind::kVec2: {
      MO_ASSIGN_OR_RETURN(const Vec2 v, Expect<Vec2>(value));
      return Json::array({v.x, v.y});
    }
    case TypeKind::kVec3: {
      MO_ASSIGN_OR_RETURN(const Vec3 v, Expect<Vec3>(value));
      return Json::array({v.x, v.y, v.z});
    }
    case TypeKind::kVec4: {
      MO_ASSIGN_OR_RETURN(const Vec4 v, Expect<Vec4>(value));
      return Json::array({v.x, v.y, v.z, v.w});
    }
    case TypeKind::kQuat: {
      MO_ASSIGN_OR_RETURN(const Quat q, Expect<Quat>(value));
      return Json::array({q.x, q.y, q.z, q.w});
    }
    case TypeKind::kColor: {
      MO_ASSIGN_OR_RETURN(const Color c, Expect<Color>(value));
      return Json::array({c.r, c.g, c.b, c.a});
    }
    case TypeKind::kEntity:
      return EntityToJson(value, context);
    case TypeKind::kAsset:
      return AssetToJson(value, context);
    case TypeKind::kJson: {
      const auto* const list = std::get_if<ScriptList>(&value);
      const auto* const table = std::get_if<ScriptTable>(&value);
      // Lua does not tell which of the two an empty table is.
      if (list && list->empty()) return Json::object();
      if (table) return AnyToJson(value, context);
      return Status(
          StatusCode::kInvalidArgument,
          std::format("must be a table with names, not {}", TypeNameOf(value)));
    }
    case TypeKind::kList:
      return ListToJson(type, value, context);
    case TypeKind::kOptional:
      if (value.is_nil()) return Json();
      return FieldToJson(*type.element, value, context);
    case TypeKind::kStruct: {
      MO_ASSIGN_OR_RETURN(const ScriptTable table, Expect<ScriptTable>(value));
      return FieldsToJson(*type.structure, table, context);
    }
  }
  return Status(StatusCode::kInternal, "unknown type");
}

StatusOr<const FieldInfo*> FindField(const StructInfo& info,
                                     std::string_view name) {
  if (const FieldInfo* const field = info.FindField(name)) return field;
  std::vector<std::string_view> names;
  names.reserve(info.fields.size());
  for (const FieldInfo& field : info.fields) names.push_back(field.name);
  return Status(StatusCode::kNotFound,
                std::format("{} has no field \"{}\"{}", info.name, name,
                            DidYouMean(name, names)));
}

StatusOr<Json> FieldsToJson(const StructInfo& info, const ScriptTable& values,
                            const ScriptContext& context) {
  Json json = Json::object();
  for (const auto& [name, value] : values.fields) {
    MO_ASSIGN_OR_RETURN(const FieldInfo* const field, FindField(info, name));
    StatusOr<Json> converted = FieldToJson(*field->type, value, context);
    if (!converted.ok()) return converted.status().WithContext(name);
    json[name] = *std::move(converted);
  }
  return json;
}

}  // namespace moengine
