#include "moengine/script/script_json.h"

#include <cmath>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <string>
#include <utility>

#include "moengine/scene/components.h"

namespace moengine {

namespace {

Json DescribeNumber(double number) {
  if (std::isfinite(number)) return number;
  return std::isnan(number) ? "nan" : number > 0 ? "inf" : "-inf";
}

}  // namespace

StatusOr<Json> JsonFromScript(const ScriptValue& value) {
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
  if (const auto* const list = std::get_if<ScriptList>(&value)) {
    Json json = Json::array();
    for (const ScriptValue& element : *list) {
      MO_ASSIGN_OR_RETURN(Json converted, JsonFromScript(element));
      json.push_back(std::move(converted));
    }
    return json;
  }
  if (const auto* const table = std::get_if<ScriptTable>(&value)) {
    Json json = Json::object();
    for (const auto& [name, field] : table->fields) {
      MO_ASSIGN_OR_RETURN(json[name], JsonFromScript(field));
    }
    return json;
  }
  return Status(StatusCode::kInvalidArgument,
                std::format("a {} cannot be stored", TypeNameOf(value)));
}

ScriptValue ScriptFromJson(const Json& json) {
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
    for (const Json& element : json) list.push_back(ScriptFromJson(element));
    return list;
  }
  if (!json.is_object()) return ScriptValue();
  ScriptTable table;
  for (const auto& [name, value] : json.items()) {
    table.Set(name, ScriptFromJson(value));
  }
  return table;
}

namespace {

Json DescribeEntity(Entity entity, const Scene& scene) {
  if (!scene.IsAlive(entity)) return "(destroyed entity)";
  return {{"entity", scene.Id(entity).ToString()},
          {"name", scene.TryGet<Name>(entity)->name}};
}

Json DescribeComponent(const ComponentRef& component, const Scene& scene) {
  if (!scene.IsAlive(component.entity) ||
      !scene.HasComponent(component.entity, *component.type)) {
    return "(removed " + component.type->name + ")";
  }
  StatusOr<Json> fields = scene.GetComponent(component.entity, *component.type);
  // Such as NaN in a field.
  return fields.ok() ? *std::move(fields) : Json(fields.status().ToString());
}

}  // namespace

Json DescribeScriptValue(const ScriptValue& value, const Scene& scene) {
  const auto numbers = [](std::initializer_list<float> elements) {
    Json list = Json::array();
    for (const float element : elements) {
      list.push_back(DescribeNumber(double{element}));
    }
    return list;
  };
  if (const auto* const number = std::get_if<double>(&value)) {
    return DescribeNumber(*number);
  }
  if (const auto* const v2 = std::get_if<Vec2>(&value)) {
    return numbers({v2->x, v2->y});
  }
  if (const auto* const v3 = std::get_if<Vec3>(&value)) {
    return numbers({v3->x, v3->y, v3->z});
  }
  if (const auto* const v4 = std::get_if<Vec4>(&value)) {
    return numbers({v4->x, v4->y, v4->z, v4->w});
  }
  if (const auto* const q = std::get_if<Quat>(&value)) {
    return numbers({q->x, q->y, q->z, q->w});
  }
  if (const auto* const color = std::get_if<Color>(&value)) {
    return numbers({color->r, color->g, color->b, color->a});
  }
  if (const auto* const entity = std::get_if<Entity>(&value)) {
    return DescribeEntity(*entity, scene);
  }
  if (const auto* const component = std::get_if<ComponentRef>(&value)) {
    return DescribeComponent(*component, scene);
  }
  if (const auto* const list = std::get_if<ScriptList>(&value)) {
    Json json = Json::array();
    for (const ScriptValue& element : *list) {
      json.push_back(DescribeScriptValue(element, scene));
    }
    return json;
  }
  if (const auto* const table = std::get_if<ScriptTable>(&value)) {
    Json json = Json::object();
    for (const auto& [name, field] : table->fields) {
      json[name] = DescribeScriptValue(field, scene);
    }
    return json;
  }
  StatusOr<Json> json = JsonFromScript(value);
  return json.ok() ? *std::move(json)
                   : Json("(" + std::string(TypeNameOf(value)) + ")");
}

}  // namespace moengine
