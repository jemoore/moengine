#include "moengine/reflect/type_registry.h"

#include <algorithm>

#include "moengine/reflect/fields.h"
#include "moengine/reflect/suggest.h"

namespace moengine {
namespace {

// Lua and agents use these names, so they have to be identifiers.
bool IsIdentifier(std::string_view name) {
  const auto is_letter = [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
  };
  return !name.empty() && is_letter(name[0]) &&
         std::all_of(name.begin(), name.end(), [&](char c) {
           return is_letter(c) || (c >= '0' && c <= '9');
         });
}

bool HasNumbers(const TypeInfo& type) {
  switch (type.kind) {
    case TypeKind::kInt:
    case TypeKind::kFloat:
    case TypeKind::kVec2:
    case TypeKind::kVec3:
    case TypeKind::kVec4:
    case TypeKind::kColor:
      return true;
    case TypeKind::kList:
    case TypeKind::kOptional:
      return HasNumbers(*type.element);
    default:
      return false;
  }
}

bool HasAssets(const TypeInfo& type) {
  return type.kind == TypeKind::kAsset ||
         (type.kind == TypeKind::kList && HasAssets(*type.element));
}

FieldInfo& LastField(StructInfo& info) {
  MO_CHECK(!info.fields.empty(), "add a field first");
  return info.fields.back();
}

// A default that cannot be loaded would make every saved file invalid.
void CheckDefault(const StructInfo& info, const FieldInfo& field) {
  const StructInfo::Object object = info.make();
  const Status status =
      SetField(info, field.name, field.default_value, object.get());
  MO_CHECK(status.ok(), "invalid default: " + status.ToString());
}

}  // namespace

const FieldInfo* StructInfo::FindField(std::string_view field_name) const {
  const auto it = std::find_if(
      fields.begin(), fields.end(),
      [&](const FieldInfo& field) { return field.name == field_name; });
  return it == fields.end() ? nullptr : &*it;
}

namespace internal {

void FailUnregisteredType() {
  CheckFailed(__FILE__, __LINE__, "registered",
              "register enums and structs before the structs that use them");
}

void FinishField(StructInfo& info, const void* default_object) {
  FieldInfo& field = info.fields.back();
  MO_CHECK(IsIdentifier(field.name), "field names must be identifiers");
  MO_CHECK(info.FindField(field.name) == &field, "field registered twice");
  StatusOr<Json> value = GetField(info, field.name, default_object);
  MO_CHECK(value.ok(), "invalid default: " + value.status().ToString());
  field.default_value = *std::move(value);
  CheckDefault(info, field);
}

void SetDoc(StructInfo& info, std::string_view doc) {
  (info.fields.empty() ? info.doc : info.fields.back().doc) = doc;
}

void SetRange(StructInfo& info, double min, double max) {
  FieldInfo& field = LastField(info);
  MO_CHECK(min <= max, "empty range");
  MO_CHECK(HasNumbers(*field.type), "only numbers have a range");
  field.range = {.min = min, .max = max};
  CheckDefault(info, field);
}

void SetUnit(StructInfo& info, std::string_view unit) {
  LastField(info).unit = unit;
}

void SetAssetType(StructInfo& info, std::string_view type) {
  FieldInfo& field = LastField(info);
  MO_CHECK(HasAssets(*field.type), "not an asset");
  field.asset_type = type;
}

void SetRequired(StructInfo& info) { LastField(info).required = true; }

}  // namespace internal

TypeInfo& TypeRegistry::AddType(std::type_index type, std::string_view name) {
  // Built-in types and lists have no name.
  if (!name.empty()) {
    MO_CHECK(IsIdentifier(name), "type names must be identifiers");
    MO_CHECK(std::find(names_.begin(), names_.end(), name) == names_.end(),
             "type name registered twice");
    names_.emplace_back(name);
  }
  const auto [it, inserted] =
      types_.emplace(type, std::make_unique<TypeInfo>());
  MO_CHECK(inserted, "type registered twice");
  return *it->second;
}

StructInfo& TypeRegistry::AddStructInfo(std::type_index type,
                                        std::string_view name) {
  MO_CHECK(!name.empty(), "structs need a name");
  TypeInfo& type_info = AddType(type, name);
  StructInfo& info = *structs_.emplace_back(std::make_unique<StructInfo>());
  info.name = name;
  type_info.kind = TypeKind::kStruct;
  type_info.structure = &info;
  return info;
}

StatusOr<const StructInfo*> TypeRegistry::FindComponent(
    std::string_view name) const {
  if (const auto it = components_.find(name); it != components_.end()) {
    return it->second;
  }
  std::vector<std::string_view> names;
  names.reserve(components_.size());
  for (const auto& [other, info] : components_) names.push_back(other);
  return Status(StatusCode::kNotFound, "unknown component \"" +
                                           std::string(name) + "\"" +
                                           DidYouMean(name, names));
}

}  // namespace moengine
