#include "moengine/script/script_value.h"

#include <algorithm>
#include <array>

namespace moengine {
namespace {

auto LowerBound(auto& fields, std::string_view name) {
  return std::ranges::lower_bound(fields, name, {}, &ScriptField::name);
}

}  // namespace

ScriptTable::ScriptTable() = default;
ScriptTable::~ScriptTable() = default;
ScriptTable::ScriptTable(const ScriptTable&) = default;
ScriptTable::ScriptTable(ScriptTable&&) noexcept = default;
ScriptTable& ScriptTable::operator=(const ScriptTable&) = default;
ScriptTable& ScriptTable::operator=(ScriptTable&&) noexcept = default;

const ScriptValue* ScriptTable::Find(std::string_view name) const {
  const auto it = LowerBound(fields, name);
  return it != fields.end() && it->name == name ? &it->value : nullptr;
}

void ScriptTable::Set(std::string_view name, ScriptValue value) {
  const auto it = LowerBound(fields, name);
  if (it != fields.end() && it->name == name) {
    it->value = std::move(value);
    return;
  }
  fields.insert(it, {.name = std::string(name), .value = std::move(value)});
}

bool operator==(const ScriptTable& a, const ScriptTable& b) {
  return a.fields == b.fields;
}

std::string_view TypeNameOf(const ScriptValue& value) {
  constexpr auto kNames = std::to_array<std::string_view>(
      {"nil", "boolean", "number", "number", "string", "Vec2", "Vec3", "Vec4",
       "Quat", "Color", "Entity", "component", "function", "object", "list",
       "table"});
  static_assert(kNames.size() == std::variant_size_v<ScriptValue::Variant>);
  if (const auto* const component = std::get_if<ComponentRef>(&value)) {
    return component->type->name;
  }
  return kNames.at(value.index());
}

}  // namespace moengine
