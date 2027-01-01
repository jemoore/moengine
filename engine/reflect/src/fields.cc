#include "moengine/reflect/fields.h"

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "moengine/core/check.h"
#include "moengine/core/math.h"
#include "moengine/core/suggest.h"
#include "moengine/reflect/references.h"

namespace moengine {
namespace {

Status Invalid(const std::string& path, const std::string& message) {
  return Status(StatusCode::kInvalidArgument, path + ": " + message);
}

std::string Member(std::string path, std::string_view name) {
  path += '.';
  path += name;
  return path;
}

std::string At(const std::string& path, size_t index) {
  return path + "[" + std::to_string(index) + "]";
}

// ---- Writing ------------------------------------------------------------

// 0.1f is 0.100000001490116... as a double. Returns the double for the shortest
// text that means the same float, so that files say 0.1.
StatusOr<Json> FloatToJson(float value, const std::string& path) {
  if (!std::isfinite(value)) return Invalid(path, "is not a finite number");
  if (value == 0) return std::signbit(value) ? Json(-0.0) : Json(0);
  std::array<char, 32> text;
  const std::to_chars_result result =
      std::to_chars(text.data(), text.data() + text.size(), value);
  MO_CHECK(result.ec == std::errc(), "a float has at most 16 characters");
  StatusOr<Json> number = ParseJson(std::string_view(text.data(), result.ptr));
  if (number.ok() && number->get<float>() == value) return number;
  return Json(double{value});
}

StatusOr<Json> FloatsToJson(std::span<const float> values,
                            const std::string& path) {
  Json result = Json::array();
  for (size_t i = 0; i < values.size(); ++i) {
    MO_ASSIGN_OR_RETURN(Json number, FloatToJson(values[i], At(path, i)));
    result.push_back(std::move(number));
  }
  return result;
}

StatusOr<Json> StructToJson(const StructInfo& info, const void* object,
                            FieldSelection selection, const std::string& path);

StatusOr<Json> ValueToJson(const TypeInfo& type, const void* value,
                           const std::string& path) {
  switch (type.kind) {
    case TypeKind::kBool:
      return Json(*static_cast<const bool*>(value));
    case TypeKind::kInt:
      return Json(type.load_int(value));
    case TypeKind::kFloat:
      return FloatToJson(*static_cast<const float*>(value), path);
    case TypeKind::kString:
      return Json(*static_cast<const std::string*>(value));
    case TypeKind::kEnum: {
      const int64_t number = type.load_int(value);
      for (const auto& [name, other] : type.enum_values) {
        if (other == number) return Json(name);
      }
      return Invalid(path, "has no name for " + std::to_string(number));
    }
    case TypeKind::kVec2: {
      const Vec2& v = *static_cast<const Vec2*>(value);
      return FloatsToJson(std::array{v.x, v.y}, path);
    }
    case TypeKind::kVec3: {
      const Vec3& v = *static_cast<const Vec3*>(value);
      return FloatsToJson(std::array{v.x, v.y, v.z}, path);
    }
    case TypeKind::kVec4: {
      const Vec4& v = *static_cast<const Vec4*>(value);
      return FloatsToJson(std::array{v.x, v.y, v.z, v.w}, path);
    }
    case TypeKind::kQuat: {
      const Quat& q = *static_cast<const Quat*>(value);
      return FloatsToJson(std::array{q.x, q.y, q.z, q.w}, path);
    }
    case TypeKind::kColor: {
      const Color& c = *static_cast<const Color*>(value);
      return FloatsToJson(std::array{c.r, c.g, c.b, c.a}, path);
    }
    case TypeKind::kEntity: {
      const EntityId& id = *static_cast<const EntityId*>(value);
      return id.is_nil() ? Json(nullptr) : Json(id.ToString());
    }
    case TypeKind::kAsset:
      return AssetRefToJson(*static_cast<const AssetRef*>(value));
    case TypeKind::kJson:
      return *static_cast<const Json*>(value);
    case TypeKind::kList: {
      Json result = Json::array();
      const size_t size = type.list_size(value);
      for (size_t i = 0; i < size; ++i) {
        MO_ASSIGN_OR_RETURN(
            Json element,
            ValueToJson(*type.element, type.list_at(value, i), At(path, i)));
        result.push_back(std::move(element));
      }
      return result;
    }
    case TypeKind::kOptional: {
      const void* const element = type.optional_get(value);
      if (!element) return Json(nullptr);
      return ValueToJson(*type.element, element, path);
    }
    case TypeKind::kStruct:
      return StructToJson(*type.structure, value, FieldSelection::kAll, path);
  }
  return Status(StatusCode::kInternal, "unknown type kind");
}

StatusOr<Json> StructToJson(const StructInfo& info, const void* object,
                            FieldSelection selection, const std::string& path) {
  Json result = Json::object();
  for (const FieldInfo& field : info.fields) {
    MO_ASSIGN_OR_RETURN(Json value,
                        ValueToJson(*field.type, field.AddressIn(object),
                                    Member(path, field.name)));
    if (selection == FieldSelection::kChanged && value == field.default_value) {
      continue;
    }
    result[field.name] = std::move(value);
  }
  return result;
}

// ---- Reading ------------------------------------------------------------

std::string RangeText(const NumberRange& range) {
  return Json(range.min).dump() + " to " + Json(range.max).dump();
}

Status ReadInt(const FieldInfo& field, const TypeInfo& type, const Json& json,
               const std::string& path, int64_t* out) {
  // Lua and some JSON tools write whole numbers as 3.0.
  const double number = json.is_number() ? json.get<double>() : NAN;
  if (!(std::trunc(number) == number)) {
    return Invalid(path, "expected a whole number");
  }
  // Within 32 bits a double is exact. Compare before converting: the conversion
  // of a number that does not fit is undefined.
  if (number < static_cast<double>(type.int_min) ||
      number > static_cast<double>(type.int_max)) {
    return Invalid(path, "must be from " + std::to_string(type.int_min) +
                             " to " + std::to_string(type.int_max));
  }
  if (field.range && (number < field.range->min || number > field.range->max)) {
    return Invalid(path, "must be from " + RangeText(*field.range));
  }
  *out = static_cast<int64_t>(number);
  return OkStatus();
}

Status ReadFloat(const FieldInfo& field, const Json& json,
                 const std::string& path, float* out) {
  if (!json.is_number()) return Invalid(path, "expected a number");
  // Checked after rounding: the shortest text for the largest float is slightly
  // more than that float.
  const auto value = static_cast<float>(json.get<double>());
  if (!std::isfinite(value)) {
    return Invalid(path, "is not a finite 32-bit number");
  }
  // Compared as float: 0.01f is less than 0.01.
  if (field.range && (value < static_cast<float>(field.range->min) ||
                      value > static_cast<float>(field.range->max))) {
    return Invalid(path, "must be from " + RangeText(*field.range));
  }
  *out = value;
  return OkStatus();
}

Status ReadFloats(const FieldInfo& field, const Json& json,
                  const std::string& path, std::span<float> out) {
  if (!json.is_array() || json.size() != out.size()) {
    return Invalid(
        path, "expected a list of " + std::to_string(out.size()) + " numbers");
  }
  for (size_t i = 0; i < out.size(); ++i) {
    MO_RETURN_IF_ERROR(ReadFloat(field, json[i], At(path, i), &out[i]));
  }
  return OkStatus();
}

Status ReadQuat(const FieldInfo& field, const Json& json,
                const std::string& path, Quat* out) {
  if (json.is_array() && json.size() == 3) {
    std::array<float, 3> degrees;
    MO_RETURN_IF_ERROR(ReadFloats(field, json, path, degrees));
    // Far more than a turn is a mistake, and too much for sine and cosine.
    for (size_t i = 0; i < degrees.size(); ++i) {
      if (std::abs(degrees[i]) > 3600.0f) {
        return Invalid(At(path, i), "must be from -3600 to 3600 degrees");
      }
    }
    *out = QuatFromEulerDegrees({degrees[0], degrees[1], degrees[2]});
    return OkStatus();
  }
  if (!json.is_array() || json.size() != 4) {
    return Invalid(path,
                   "expected angles in degrees [pitch, yaw, roll] or a "
                   "quaternion [x, y, z, w]");
  }
  std::array<float, 4> v;
  MO_RETURN_IF_ERROR(ReadFloats(field, json, path, v));
  const Quat rotation(v[3], v[0], v[1], v[2]);
  const float length = glm::length(rotation);
  // Far off, it is probably not meant as a quaternion.
  if (!(std::abs(length - 1.0f) <= 0.01f)) {
    return Invalid(path, "expected a quaternion [x, y, z, w] of length 1");
  }
  // Rounding alone is left as it is, so that loading and saving changes
  // nothing.
  *out = std::abs(length - 1.0f) <= 1e-6f ? rotation : rotation / length;
  return OkStatus();
}

Status ReadColor(const FieldInfo& field, const Json& json,
                 const std::string& path, Color* out) {
  std::array<float, 4> v = {0, 0, 0, 1};
  const bool has_alpha = json.is_array() && json.size() == 4;
  if (!json.is_array() || (json.size() != 3 && !has_alpha)) {
    return Invalid(path, "expected a color [r, g, b] or [r, g, b, a]");
  }
  MO_RETURN_IF_ERROR(
      ReadFloats(field, json, path, std::span(v).first(json.size())));
  for (size_t i = 0; i < v.size(); ++i) {
    if (v[i] < 0) return Invalid(At(path, i), "must not be negative");
  }
  if (v[3] > 1) return Invalid(At(path, 3), "alpha must be from 0 to 1");
  *out = {.r = v[0], .g = v[1], .b = v[2], .a = v[3]};
  return OkStatus();
}

Status ReadString(const Json& json, const std::string& path, std::string* out) {
  if (!json.is_string()) return Invalid(path, "expected a string");
  // Text from a file is valid already, but not text from Lua.
  if (!WriteJson(json, JsonStyle::kCompact).ok()) {
    return Invalid(path, "is not valid UTF-8");
  }
  *out = json.get<std::string>();
  return OkStatus();
}

template <typename Id>
Status ReadId(const Json& json, const std::string& path, Id* out) {
  if (!json.is_string()) return Invalid(path, "expected an ID");
  const StatusOr<Id> id = Id::Parse(json.get_ref<const std::string&>());
  if (!id.ok()) return id.status().WithContext(path);
  *out = *id;
  return OkStatus();
}

Status ReadAsset(const Json& json, const std::string& path, AssetRef* out) {
  StatusOr<AssetRef> asset = AssetRefFromJson(json);
  if (!asset.ok()) return asset.status().WithContext(path);
  *out = *std::move(asset);
  return OkStatus();
}

Status ReadFields(const StructInfo& info, const Json& json,
                  const std::string& path, void* object);
Status CheckRequired(const StructInfo& info, const Json& json,
                     const std::string& path);

// May leave `out` partly changed if it fails.
Status ReadValue(const FieldInfo& field, const TypeInfo& type, const Json& json,
                 const std::string& path, void* out) {
  switch (type.kind) {
    case TypeKind::kBool:
      if (!json.is_boolean()) return Invalid(path, "expected true or false");
      *static_cast<bool*>(out) = json.get<bool>();
      return OkStatus();
    case TypeKind::kInt: {
      int64_t number = 0;
      MO_RETURN_IF_ERROR(ReadInt(field, type, json, path, &number));
      type.store_int(out, number);
      return OkStatus();
    }
    case TypeKind::kFloat:
      return ReadFloat(field, json, path, static_cast<float*>(out));
    case TypeKind::kString:
      return ReadString(json, path, static_cast<std::string*>(out));
    case TypeKind::kEnum: {
      std::string text;
      MO_RETURN_IF_ERROR(ReadString(json, path, &text));
      std::vector<std::string_view> names;
      names.reserve(type.enum_values.size());
      for (const auto& [name, number] : type.enum_values) {
        if (name == text) {
          type.store_int(out, number);
          return OkStatus();
        }
        names.push_back(name);
      }
      return Invalid(
          path, "unknown value \"" + text + "\"" + DidYouMean(text, names));
    }
    case TypeKind::kVec2: {
      std::array<float, 2> v;
      MO_RETURN_IF_ERROR(ReadFloats(field, json, path, v));
      *static_cast<Vec2*>(out) = {v[0], v[1]};
      return OkStatus();
    }
    case TypeKind::kVec3: {
      std::array<float, 3> v;
      MO_RETURN_IF_ERROR(ReadFloats(field, json, path, v));
      *static_cast<Vec3*>(out) = {v[0], v[1], v[2]};
      return OkStatus();
    }
    case TypeKind::kVec4: {
      std::array<float, 4> v;
      MO_RETURN_IF_ERROR(ReadFloats(field, json, path, v));
      *static_cast<Vec4*>(out) = {v[0], v[1], v[2], v[3]};
      return OkStatus();
    }
    case TypeKind::kQuat:
      return ReadQuat(field, json, path, static_cast<Quat*>(out));
    case TypeKind::kColor:
      return ReadColor(field, json, path, static_cast<Color*>(out));
    case TypeKind::kEntity:
      if (json.is_null()) {
        *static_cast<EntityId*>(out) = EntityId();
        return OkStatus();
      }
      return ReadId(json, path, static_cast<EntityId*>(out));
    case TypeKind::kAsset:
      return ReadAsset(json, path, static_cast<AssetRef*>(out));
    case TypeKind::kJson:
      if (!json.is_object()) return Invalid(path, "expected an object");
      // What cannot be written to a file, such as NaN or wrong UTF-8.
      if (const auto text = WriteJson(json, JsonStyle::kCompact); !text.ok()) {
        return text.status().WithContext(path);
      }
      *static_cast<Json*>(out) = json;
      return OkStatus();
    case TypeKind::kList:
      if (!json.is_array()) return Invalid(path, "expected a list");
      type.list_clear(out);
      for (size_t i = 0; i < json.size(); ++i) {
        MO_RETURN_IF_ERROR(ReadValue(field, *type.element, json[i], At(path, i),
                                     type.list_append(out)));
      }
      return OkStatus();
    case TypeKind::kOptional:
      if (json.is_null()) {
        type.optional_reset(out);
        return OkStatus();
      }
      return ReadValue(field, *type.element, json, path,
                       type.optional_emplace(out));
    case TypeKind::kStruct: {
      // Fields that are not given get their default, not their old value.
      const StructInfo::Object fresh = type.structure->make();
      MO_RETURN_IF_ERROR(ReadFields(*type.structure, json, path, fresh.get()));
      MO_RETURN_IF_ERROR(CheckRequired(*type.structure, json, path));
      type.structure->move_assign(out, fresh.get());
      return OkStatus();
    }
  }
  return Status(StatusCode::kInternal, "unknown type kind");
}

Status UnknownField(const StructInfo& info, std::string_view name,
                    const std::string& path) {
  std::vector<std::string_view> names;
  names.reserve(info.fields.size());
  for (const FieldInfo& field : info.fields) names.push_back(field.name);
  return Invalid(path, "unknown field \"" + std::string(name) + "\"" +
                           DidYouMean(name, names));
}

Status ReadFields(const StructInfo& info, const Json& json,
                  const std::string& path, void* object) {
  if (!json.is_object()) return Invalid(path, "expected an object with fields");
  for (const auto& [name, value] : json.items()) {
    const FieldInfo* const field = info.FindField(name);
    if (!field) return UnknownField(info, name, path);
    MO_RETURN_IF_ERROR(ReadValue(*field, *field->type, value,
                                 Member(path, name), field->address(object)));
  }
  return OkStatus();
}

Status CheckRequired(const StructInfo& info, const Json& json,
                     const std::string& path) {
  for (const FieldInfo& field : info.fields) {
    if (!field.required) continue;
    const auto it = json.find(field.name);
    if (it == json.end() || it->is_null()) {
      return Invalid(path, "\"" + field.name + "\" is missing");
    }
  }
  return OkStatus();
}

void VisitJson(Json& json, const std::function<void(EntityId&)>& visit) {
  if (json.is_object() && json.size() == 1 && json.contains("entity")) {
    Json& text = json["entity"];
    if (!text.is_string()) return;
    const StatusOr<EntityId> id =
        EntityId::Parse(text.get_ref<const std::string&>());
    if (!id.ok()) return;
    EntityId changed = *id;
    visit(changed);
    text = changed.is_nil() ? Json() : Json(changed.ToString());
    return;
  }
  if (!json.is_structured()) return;
  for (Json& element : json) VisitJson(element, visit);
}

void VisitValue(const TypeInfo& type, void* value,
                const std::function<void(EntityId&)>& visit) {
  if (type.kind == TypeKind::kEntity) {
    visit(*static_cast<EntityId*>(value));
  } else if (type.kind == TypeKind::kJson) {
    VisitJson(*static_cast<Json*>(value), visit);
  } else if (type.kind == TypeKind::kStruct) {
    VisitEntityRefs(*type.structure, value, visit);
  } else if (type.kind == TypeKind::kOptional) {
    // The optional is not const, so neither is its value.
    if (void* const element = const_cast<void*>(type.optional_get(value))) {
      VisitValue(*type.element, element, visit);
    }
  } else if (type.kind == TypeKind::kList) {
    const size_t size = type.list_size(value);
    for (size_t i = 0; i < size; ++i) {
      // The list is not const, so neither are its elements.
      VisitValue(*type.element, const_cast<void*>(type.list_at(value, i)),
                 visit);
    }
  }
}

using AssetVisitor =
    std::function<void(const AssetRef& asset, const std::string& type)>;

// Free JSON has them as {"asset": {"id": ..., "path": ...}}.
void VisitAssetsInJson(const Json& json, const AssetVisitor& visit) {
  if (json.is_object() && json.size() == 1 && json.contains("asset")) {
    const StatusOr<AssetRef> asset = AssetRefFromJson(json["asset"]);
    if (asset.ok() && !asset->id.is_nil()) visit(*asset, "");
    return;
  }
  if (!json.is_structured()) return;
  for (const Json& element : json) VisitAssetsInJson(element, visit);
}

void VisitAssetsInValue(const TypeInfo& type, const void* value,
                        const std::string& asset_type,
                        const AssetVisitor& visit) {
  if (type.kind == TypeKind::kAsset) {
    const AssetRef& asset = *static_cast<const AssetRef*>(value);
    if (!asset.id.is_nil()) visit(asset, asset_type);
  } else if (type.kind == TypeKind::kJson) {
    VisitAssetsInJson(*static_cast<const Json*>(value), visit);
  } else if (type.kind == TypeKind::kStruct) {
    VisitAssetRefs(*type.structure, value, visit);
  } else if (type.kind == TypeKind::kOptional) {
    if (const void* const element = type.optional_get(value)) {
      VisitAssetsInValue(*type.element, element, asset_type, visit);
    }
  } else if (type.kind == TypeKind::kList) {
    for (size_t i = 0; i < type.list_size(value); ++i) {
      VisitAssetsInValue(*type.element, type.list_at(value, i), asset_type,
                         visit);
    }
  }
}

Status CompleteAsset(const AssetFinder& find, const std::string& path,
                     Json& asset) {
  if (!asset.is_object() || asset.size() != 1 || !asset.contains("path") ||
      !asset["path"].is_string()) {
    return OkStatus();
  }
  const StatusOr<AssetRef> found =
      find(asset["path"].get_ref<const std::string&>());
  if (!found.ok()) return found.status().WithContext(path);
  asset = AssetRefToJson(*found);
  return OkStatus();
}

// As in VisitAssetsInJson.
Status CompleteAssetsInJson(const AssetFinder& find, const std::string& path,
                            Json& json) {
  if (json.is_object() && json.size() == 1 && json.contains("asset")) {
    return CompleteAsset(find, path, json["asset"]);
  }
  if (!json.is_structured()) return OkStatus();
  for (Json& element : json) {
    MO_RETURN_IF_ERROR(CompleteAssetsInJson(find, path, element));
  }
  return OkStatus();
}

Status CompleteAssetsInFields(const StructInfo& info, const AssetFinder& find,
                              const std::string& path, Json& values);

Status CompleteAssetsInValue(const TypeInfo& type, const AssetFinder& find,
                             const std::string& path, Json& json) {
  if (type.kind == TypeKind::kAsset) return CompleteAsset(find, path, json);
  if (type.kind == TypeKind::kJson) {
    return CompleteAssetsInJson(find, path, json);
  }
  if (type.kind == TypeKind::kStruct) {
    return CompleteAssetsInFields(*type.structure, find, path, json);
  }
  if (type.kind == TypeKind::kOptional) {
    return CompleteAssetsInValue(*type.element, find, path, json);
  }
  if (type.kind == TypeKind::kList && json.is_array()) {
    for (size_t i = 0; i < json.size(); ++i) {
      MO_RETURN_IF_ERROR(
          CompleteAssetsInValue(*type.element, find, At(path, i), json[i]));
    }
  }
  return OkStatus();
}

Status CompleteAssetsInFields(const StructInfo& info, const AssetFinder& find,
                              const std::string& path, Json& values) {
  if (!values.is_object()) return OkStatus();
  for (const auto& [name, value] : values.items()) {
    if (const FieldInfo* const field = info.FindField(name)) {
      MO_RETURN_IF_ERROR(
          CompleteAssetsInValue(*field->type, find, Member(path, name), value));
    }
  }
  return OkStatus();
}

}  // namespace

Status CompleteAssetRefs(const StructInfo& info, const AssetFinder& find,
                         Json& values) {
  return CompleteAssetsInFields(info, find, info.name, values);
}

Json AssetRefToJson(const AssetRef& asset) {
  if (asset.id.is_nil()) return nullptr;
  Json result = {{"id", asset.id.ToString()}};
  if (!asset.path.empty()) result["path"] = asset.path;
  return result;
}

StatusOr<AssetRef> AssetRefFromJson(const Json& json) {
  AssetRef asset;
  if (json.is_null()) return asset;
  if (!json.is_object() || !json.contains("id")) {
    return Status(StatusCode::kInvalidArgument,
                  R"(expected null or {"id": ..., "path": ...})");
  }
  for (const auto& [key, value] : json.items()) {
    if (key == "id") {
      MO_RETURN_IF_ERROR(ReadId(value, key, &asset.id));
    } else if (key == "path") {
      MO_RETURN_IF_ERROR(ReadString(value, key, &asset.path));
    } else {
      return Status(StatusCode::kInvalidArgument,
                    "unknown key \"" + key + "\"");
    }
  }
  return asset;
}

void VisitEntityRefs(const StructInfo& info, void* object,
                     const std::function<void(EntityId&)>& visit) {
  for (const FieldInfo& field : info.fields) {
    VisitValue(*field.type, field.address(object), visit);
  }
}

void VisitAssetRefs(const StructInfo& info, const void* object,
                    const AssetVisitor& visit) {
  for (const FieldInfo& field : info.fields) {
    VisitAssetsInValue(*field.type, field.AddressIn(object), field.asset_type,
                       visit);
  }
}

Status SetFields(const StructInfo& info, const Json& values, void* object) {
  // Changes a copy, so that an error leaves the object as it was.
  const StructInfo::Object copy = info.clone(object);
  MO_RETURN_IF_ERROR(ReadFields(info, values, info.name, copy.get()));
  info.move_assign(object, copy.get());
  return OkStatus();
}

Status ReadStruct(const StructInfo& info, const Json& values, void* object) {
  MO_RETURN_IF_ERROR(ReadFields(info, values, info.name, object));
  return CheckRequired(info, values, info.name);
}

Status SetField(const StructInfo& info, std::string_view field,
                const Json& value, void* object) {
  Json values = Json::object();
  values[std::string(field)] = value;
  return SetFields(info, values, object);
}

StatusOr<Json> GetField(const StructInfo& info, std::string_view field,
                        const void* object) {
  const FieldInfo* const found = info.FindField(field);
  if (!found) return UnknownField(info, field, info.name);
  return ValueToJson(*found->type, found->AddressIn(object),
                     info.name + "." + found->name);
}

StatusOr<Json> GetFields(const StructInfo& info, const void* object,
                         FieldSelection selection) {
  return StructToJson(info, object, selection, info.name);
}

StatusOr<Json> MigrateFields(const StructInfo& info, int version, Json fields) {
  if (version < 1) return Invalid(info.name, "versions start at 1");
  if (version > info.version) {
    return Status(StatusCode::kFailedPrecondition,
                  info.name + ": saved by a newer engine, as version " +
                      std::to_string(version) + "; this one knows up to " +
                      std::to_string(info.version));
  }
  for (int from = version; from < info.version; ++from) {
    const auto index = static_cast<size_t>(from - 1);
    if (index >= info.migrations.size()) {
      return Status(
          StatusCode::kUnimplemented,
          info.name + ": cannot upgrade from version " + std::to_string(from));
    }
    if (const Status status = info.migrations[index](fields); !status.ok()) {
      return status.WithContext(info.name + ": upgrading from version " +
                                std::to_string(from));
    }
  }
  return fields;
}

}  // namespace moengine
