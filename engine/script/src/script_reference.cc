#include "moengine/script/script_reference.h"

#include <array>
#include <format>
#include <map>
#include <string_view>
#include <utility>

#include "moengine/core/json.h"
#include "moengine/reflect/type_info.h"
#include "script_classes.h"

namespace moengine {
namespace {

constexpr std::string_view kStart = R"(# Lua reference

Generated from the engine. Do not edit it: change the text in the C++ code, and
run the tests with `MOENGINE_UPDATE_GOLDENS=1`.

A `?` marks what can be left out or be nil. Functions with a colon are called on
a value: `Entity:destroy()` means `self.entity:destroy()`. Properties are read
and written like fields.
)";

// The descriptions, in the order of kScriptCallbackNames.
constexpr auto kCallbackDocs =
    std::to_array<std::pair<std::string_view, std::string_view>>({
        {"", "Once, before anything else."},
        {"delta", "Each frame, with the seconds since the last one."},
        {"delta", "60 times per second of game time, before physics moves."},
        {"contact",
         "Colliders of this entity and another one begin to touch. `contact` "
         "has the entity `other`, `point`, `normal` and `speed`."},
        {"other", "They no longer touch. `other` is the entity."},
        {"other", "Instead of on_collision_enter if one is a trigger."},
        {"other", "Instead of on_collision_exit if one is a trigger."},
        {"", "The entity, the script or the scene ends."},
    });
static_assert(kCallbackDocs.size() == kScriptCallbackNames.size());

std::string Signature(const ScriptFunctionInfo& function) {
  std::string parameters;
  for (size_t i = function.is_method ? 1 : 0; i < function.parameters.size();
       ++i) {
    const ScriptParameter& parameter = function.parameters[i];
    if (!parameters.empty()) parameters += ", ";
    parameters += std::format("{}{}: {}", parameter.name,
                              parameter.optional ? "?" : "", parameter.type);
  }
  std::string result = std::format("{}({})", function.FullName(), parameters);
  if (!function.returns.empty()) {
    result += std::format(" -> {}{}", function.returns,
                          function.can_return_nil ? "?" : "");
  }
  return result;
}

std::string Describe(const ScriptPropertyInfo& property) {
  return std::format("- `{}.{}: {}{}`{}  \n  {}\n", property.module,
                     property.name, property.type,
                     property.can_be_nil ? "?" : "",
                     property.set ? "" : ", read only", property.doc);
}

std::string NameOf(const TypeInfo& type) {
  switch (type.kind) {
    case TypeKind::kBool:
      return "boolean";
    case TypeKind::kInt:
      return "integer";
    case TypeKind::kFloat:
      return "number";
    case TypeKind::kString:
      return "string";
    case TypeKind::kEnum: {
      std::string names;
      for (const auto& [name, value] : type.enum_values) {
        if (!names.empty()) names += " or ";
        names += std::format("\"{}\"", name);
      }
      return names;
    }
    case TypeKind::kVec2:
      return "Vec2";
    case TypeKind::kVec3:
      return "Vec3";
    case TypeKind::kVec4:
      return "Vec4";
    case TypeKind::kQuat:
      return "Quat";
    case TypeKind::kColor:
      return "Color";
    case TypeKind::kEntity:
      return "Entity?";
    case TypeKind::kAsset:
      return "asset path?";
    case TypeKind::kJson:
      return "table";
    case TypeKind::kList:
      return "list of " + NameOf(*type.element);
    case TypeKind::kOptional:
      return NameOf(*type.element) + "?";
    case TypeKind::kStruct:
      return type.structure->name;
  }
  return "";
}

std::string Describe(const FieldInfo& field) {
  std::string result =
      std::format("- `{}`: {}", field.name, NameOf(*field.type));
  if (field.range) {
    result +=
        std::format(", from {} to {}", field.range->min, field.range->max);
  }
  if (!field.unit.empty()) result += ", in " + field.unit;
  // Structs have a default for each of their fields.
  const StatusOr<std::string> value =
      WriteJson(field.default_value, JsonStyle::kCompact);
  if (value.ok() && field.type->kind != TypeKind::kStruct) {
    result += std::format(". Default: `{}`", *value);
  }
  result += '.';
  if (!field.doc.empty()) result += " " + field.doc;
  return result + '\n';
}

std::string Describe(const StructInfo& type) {
  std::string result;
  if (!type.doc.empty()) result += "\n" + type.doc + "\n";
  if (!type.fields.empty()) result += '\n';
  for (const FieldInfo& field : type.fields) result += Describe(field);
  return result;
}

// Adds the structs that a type contains.
void FindStructs(const TypeInfo& type,
                 std::map<std::string, const StructInfo*>& structs) {
  if (type.element) FindStructs(*type.element, structs);
  if (!type.structure) return;
  if (!structs.emplace(type.structure->name, type.structure).second) return;
  for (const FieldInfo& field : type.structure->fields) {
    FindStructs(*field.type, structs);
  }
}

}  // namespace

std::string WriteScriptReference(const FunctionRegistry& functions,
                                 const TypeRegistry& types) {
  std::map<std::string, std::string> modules;
  for (const auto& [name, constant] : functions.constants()) {
    modules[constant.module] +=
        std::format("- `{}`  \n  {}\n", name, constant.doc);
  }
  for (const auto& [name, property] : functions.properties()) {
    modules[property.module] += Describe(property);
  }
  for (const auto& [name, function] : functions.functions()) {
    modules[function.module] +=
        std::format("- `{}`  \n  {}\n", Signature(function), function.doc);
  }

  std::string result(kStart);
  result +=
      "\n## Callbacks\n\nFunctions of a script that the engine calls.\n\n";
  for (size_t i = 0; i < kCallbackDocs.size(); ++i) {
    const auto& [parameter, doc] = kCallbackDocs.at(i);
    result += std::format("- `{}({})`  \n  {}\n", kScriptCallbackNames.at(i),
                          parameter, doc);
  }
  result += "\n## Functions\n";
  for (const auto& [name, text] : modules) {
    result += std::format("\n### {}\n\n{}", name, text);
  }
  result +=
      "\n## Components\n\n"
      "Read and write their fields with `entity.PointLight.intensity`.\n";
  std::map<std::string, const StructInfo*> structs;
  for (const auto& [name, component] : types.components()) {
    result += std::format("\n### {} component\n{}", name, Describe(*component));
    for (const FieldInfo& field : component->fields) {
      FindStructs(*field.type, structs);
    }
  }
  if (!structs.empty()) result += "\n## Tables in fields of components\n";
  for (const auto& [name, type] : structs) {
    result += std::format("\n### {}\n{}", name, Describe(*type));
  }
  return result;
}

}  // namespace moengine
