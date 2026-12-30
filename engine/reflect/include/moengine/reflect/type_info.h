// Descriptions of types, their fields and how to reach them in memory.
//
// TypeRegistry creates these. Everything that handles components without
// knowing their C++ type uses them: files, the editor, Lua and agent tools.

#ifndef MOENGINE_REFLECT_TYPE_INFO_H_
#define MOENGINE_REFLECT_TYPE_INFO_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "moengine/core/json.h"
#include "moengine/core/status.h"

namespace moengine {

enum class TypeKind {
  kBool,
  kInt,  // Any integer type of up to 32 bits.
  kFloat,
  kString,
  kEnum,
  kVec2,
  kVec3,
  kVec4,
  kQuat,
  kColor,
  kEntity,    // EntityId
  kAsset,     // AssetRef
  kJson,      // A Json object. See fields.h.
  kList,      // std::vector
  kOptional,  // std::optional. Without a value, null in JSON.
  kStruct,
};

struct StructInfo;

struct TypeInfo {
  TypeKind kind = TypeKind::kBool;

  // For kInt and kEnum.
  int64_t (*load_int)(const void* value) = nullptr;
  void (*store_int)(void* value, int64_t number) = nullptr;

  // For kInt: what the C++ type can hold.
  int64_t int_min = 0;
  int64_t int_max = 0;

  // For kEnum: names and values, in order of registration.
  std::vector<std::pair<std::string, int64_t>> enum_values;

  // For kList and kOptional. The registry owns the element type.
  const TypeInfo* element = nullptr;

  // For kList.
  size_t (*list_size)(const void* list) = nullptr;
  const void* (*list_at)(const void* list, size_t index) = nullptr;
  void (*list_clear)(void* list) = nullptr;
  // Appends a default element and returns it.
  void* (*list_append)(void* list) = nullptr;

  // For kOptional.
  const void* (*optional_get)(const void* optional) = nullptr;  // May be null.
  void (*optional_reset)(void* optional) = nullptr;
  // Gives it a default value and returns that.
  void* (*optional_emplace)(void* optional) = nullptr;

  // For kStruct. Owned by the registry.
  const StructInfo* structure = nullptr;
};

struct NumberRange {
  double min = 0;  // Both inclusive.
  double max = 0;
};

struct FieldInfo {
  std::string name;
  std::string doc;
  std::string unit;        // Such as "m". Empty if there is none.
  std::string asset_type;  // For assets: the type expected, such as "Mesh".
  const TypeInfo* type = nullptr;

  std::optional<NumberRange> range;  // For each number in the field.

  // ReadStruct fails without it. For parameters, not for components.
  bool required = false;

  // The value in a default-constructed struct.
  Json default_value;

  // The address of this field in `object`, which must be of the struct's type.
  std::function<void*(void* object)> address;

  const void* AddressIn(const void* object) const {
    // `address` only computes a location.
    return address(const_cast<void*>(object));
  }
};

// Turns the data of one version of a component into that of the next.
//
// The data comes from a file, so nothing about it is certain. Fields that are
// missing have their default value, or that of a prefab, so change only fields
// that are present.
using Migration = std::function<Status(Json& fields)>;

struct StructInfo {
  std::string name;
  std::string doc;
  std::vector<FieldInfo> fields;  // In order of registration.

  // For components. `migrations[i]` upgrades from version i + 1.
  int version = 1;
  std::vector<Migration> migrations;

  // Type-erased construction and copying.
  using Object = std::unique_ptr<void, void (*)(void*)>;
  Object (*make)() = nullptr;
  Object (*clone)(const void* object) = nullptr;
  void (*move_assign)(void* to, void* from) = nullptr;

  const FieldInfo* FindField(std::string_view field_name) const;
};

}  // namespace moengine

#endif  // MOENGINE_REFLECT_TYPE_INFO_H_
