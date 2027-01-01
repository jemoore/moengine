// Reading and writing the fields of registered structs as JSON.
//
//   bool, integers, floats   true, 3, 0.5
//   strings, enums           "text", "dynamic"
//   Vec2, Vec3, Vec4         [x, y, ...]
//   Quat                     [x, y, z, w], of length 1. Reading also accepts
//                            degrees: [pitch, yaw, roll]
//   Color                    [r, g, b, a], linear; alpha may be left out
//   EntityId                 "<id>" or null
//   AssetRef                 {"id": "<id>", "path": "..."} or null
//   lists, structs           arrays, objects
//   Json                     any object. References to entities in it must be
//                            written as {"entity": "<id>"} to be found.

#ifndef MOENGINE_REFLECT_FIELDS_H_
#define MOENGINE_REFLECT_FIELDS_H_

#include <functional>
#include <string_view>

#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/reflect/references.h"
#include "moengine/reflect/type_info.h"

namespace moengine {

// In all of these, `object` must point to the C++ type that `info` describes.

// Every change to a component from outside C++ goes through here, so that
// nothing can store a wrong type or a value out of range.
//
// `values` is an object with the fields to change; the others keep their value.
// Structs and lists inside fields are replaced as a whole. If anything is
// wrong, returns an error that names the place, and changes nothing.
Status SetFields(const StructInfo& info, const Json& values, void* object);
Status SetField(const StructInfo& info, std::string_view field,
                const Json& value, void* object);

// Fills `object`, which has its default values, from a complete description,
// such as the parameters of a command. Unlike SetFields, fails if a required
// field is missing or null. If it fails, `object` may be partly changed.
Status ReadStruct(const StructInfo& info, const Json& values, void* object);

StatusOr<Json> GetField(const StructInfo& info, std::string_view field,
                        const void* object);

enum class FieldSelection {
  kAll,
  kChanged,  // Without fields that have their default value, for files.
};

// Fails if a value cannot be stored, such as NaN.
StatusOr<Json> GetFields(const StructInfo& info, const void* object,
                         FieldSelection selection);

// An AssetRef on its own, in the same form.
Json AssetRefToJson(const AssetRef& asset);
StatusOr<AssetRef> AssetRefFromJson(const Json& json);

using AssetFinder = std::function<StatusOr<AssetRef>(std::string_view path)>;
// Agents and people know assets by their path, but files need the ID. Changes
// each asset in `values`, which are fields of `info`, that has only a path.
// Fails if there is no such asset. Leaves other mistakes to SetFields.
Status CompleteAssetRefs(const StructInfo& info, const AssetFinder& find,
                         Json& values);

// Calls `visit` for every entity reference in `object`, including nil ones. It
// may change them.
void VisitEntityRefs(const StructInfo& info, void* object,
                     const std::function<void(EntityId& id)>& visit);

// Calls `visit` for every asset reference in `object` except for nil ones, with
// the type of asset that the field needs, such as "Mesh". That is empty if
// anything fits.
void VisitAssetRefs(const StructInfo& info, const void* object,
                    const std::function<void(const AssetRef& asset,
                                             const std::string& type)>& visit);

// Upgrades the data of a component that was saved as `version` to the current
// version. Fails if it is newer than this engine.
StatusOr<Json> MigrateFields(const StructInfo& info, int version, Json fields);

}  // namespace moengine

#endif  // MOENGINE_REFLECT_FIELDS_H_
