#include "moengine/reflect/json_schema.h"

#include <string>
#include <utility>

namespace moengine {
namespace {

void AddRange(const FieldInfo& field, Json& schema) {
  if (!field.range) return;
  schema["minimum"] = field.range->min;
  schema["maximum"] = field.range->max;
}

Json Numbers(const FieldInfo& field, int min_count, int max_count) {
  Json number = {{"type", "number"}};
  AddRange(field, number);
  return {{"type", "array"},
          {"items", std::move(number)},
          {"minItems", min_count},
          {"maxItems", max_count}};
}

// Also allows null.
Json OrNull(Json schema) {
  return {{"anyOf", {std::move(schema), {{"type", "null"}}}}};
}

Json TypeSchema(const FieldInfo& field, const TypeInfo& type) {
  switch (type.kind) {
    case TypeKind::kBool:
      return {{"type", "boolean"}};
    case TypeKind::kInt: {
      Json schema = {{"type", "integer"},
                     {"minimum", type.int_min},
                     {"maximum", type.int_max}};
      AddRange(field, schema);
      return schema;
    }
    case TypeKind::kFloat: {
      Json schema = {{"type", "number"}};
      AddRange(field, schema);
      return schema;
    }
    case TypeKind::kString:
      return {{"type", "string"}};
    case TypeKind::kEnum: {
      Json names = Json::array();
      for (const auto& [name, value] : type.enum_values) names.push_back(name);
      return {{"type", "string"}, {"enum", std::move(names)}};
    }
    case TypeKind::kVec2:
      return Numbers(field, 2, 2);
    case TypeKind::kVec3:
      return Numbers(field, 3, 3);
    case TypeKind::kVec4:
      return Numbers(field, 4, 4);
    case TypeKind::kQuat:
    case TypeKind::kColor:
      return Numbers(field, 3, 4);
    case TypeKind::kEntity: {
      Json id = {{"type", "string"}, {"format", "uuid"}};
      return field.required ? id : OrNull(std::move(id));
    }
    case TypeKind::kAsset:
      return OrNull({{"type", "object"},
                     {"properties",
                      {{"id", {{"type", "string"}, {"format", "uuid"}}},
                       {"path", {{"type", "string"}}}}},
                     {"description", "The path alone is enough."},
                     {"additionalProperties", false}});
    case TypeKind::kJson:
      return {{"type", "object"}};
    case TypeKind::kList:
      return {{"type", "array"}, {"items", TypeSchema(field, *type.element)}};
    case TypeKind::kOptional:
      return OrNull(TypeSchema(field, *type.element));
    case TypeKind::kStruct:
      return JsonSchema(*type.structure);
  }
  return Json::object();
}

std::string Description(const FieldInfo& field) {
  std::string text = field.doc;
  const auto add = [&](const std::string& more) {
    if (!text.empty()) text += ' ';
    text += more;
  };
  if (!field.unit.empty()) add("Unit: " + field.unit + ".");
  if (!field.asset_type.empty()) add("Asset type: " + field.asset_type + ".");
  if (field.type->kind == TypeKind::kColor) add("Linear RGB or RGBA.");
  if (field.type->kind == TypeKind::kQuat) {
    add("Quaternion [x, y, z, w], or angles in degrees [pitch, yaw, roll].");
  }
  return text;
}

}  // namespace

Json JsonSchema(const StructInfo& info) {
  Json properties = Json::object();
  Json required = Json::array();
  for (const FieldInfo& field : info.fields) {
    Json schema = TypeSchema(field, *field.type);
    if (std::string text = Description(field); !text.empty()) {
      schema["description"] = std::move(text);
    }
    if (field.required) {
      required.push_back(field.name);
    } else if (field.type->kind != TypeKind::kOptional) {
      schema["default"] = field.default_value;
    }
    properties[field.name] = std::move(schema);
  }
  Json result = {{"type", "object"},
                 {"properties", std::move(properties)},
                 {"additionalProperties", false}};
  if (!info.doc.empty()) result["description"] = info.doc;
  if (!required.empty()) result["required"] = std::move(required);
  return result;
}

}  // namespace moengine
