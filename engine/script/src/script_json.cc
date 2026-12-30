#include "moengine/script/script_json.h"

#include <cstdint>
#include <format>
#include <string>
#include <utility>

namespace moengine {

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

}  // namespace moengine
