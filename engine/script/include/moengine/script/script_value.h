// Values that pass between scripts and C++.

#ifndef MOENGINE_SCRIPT_SCRIPT_VALUE_H_
#define MOENGINE_SCRIPT_SCRIPT_VALUE_H_

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/reflect/type_info.h"
#include "moengine/scene/entity.h"

namespace moengine {

// Something that belongs to a script. Copies refer to the same one, which
// exists as long as any of them does. Only for use with the same ScriptVm.
template <typename Tag>
class ScriptReference {
 public:
  // Only for ScriptVm. The deleter of `reference` lets go of the target.
  explicit ScriptReference(std::shared_ptr<const int> reference)
      : reference_(std::move(reference)) {}
  const std::shared_ptr<const int>& reference() const { return reference_; }

  friend bool operator==(const ScriptReference&,
                         const ScriptReference&) = default;

 private:
  std::shared_ptr<const int> reference_;  // Never null.
};

// ScriptVm::Call runs it.
using ScriptFunction = ScriptReference<struct ScriptFunctionTag>;

// A table with a metatable, such as an instance of a class. Other tables are
// copied.
using ScriptObject = ScriptReference<struct ScriptObjectTag>;

// A component of an entity, which may no longer exist.
struct ComponentRef {
  Entity entity = kNullEntity;
  const StructInfo* type = nullptr;  // Never null.

  friend bool operator==(const ComponentRef&, const ComponentRef&) = default;
};

struct ScriptValue;
struct ScriptField;

using ScriptList = std::vector<ScriptValue>;

// A table with names, sorted by them.
struct ScriptTable {
  std::vector<ScriptField> fields;

  // Defined where ScriptField is complete.
  ScriptTable();
  ~ScriptTable();
  ScriptTable(const ScriptTable&);
  ScriptTable(ScriptTable&&) noexcept;
  ScriptTable& operator=(const ScriptTable&);
  ScriptTable& operator=(ScriptTable&&) noexcept;

  // Null if there is none.
  const ScriptValue* Find(std::string_view name) const;
  // Adds or replaces it.
  void Set(std::string_view name, ScriptValue value);
};
bool operator==(const ScriptTable& a, const ScriptTable& b);

struct ScriptValue
    : std::variant<std::monostate, bool, int64_t, double, std::string, Vec2,
                   Vec3, Vec4, Quat, Color, Entity, ComponentRef,
                   ScriptFunction, ScriptObject, ScriptList, ScriptTable> {
  using Variant = variant;
  using Variant::Variant;
  // Not a bool, which a pointer would otherwise become.
  ScriptValue(const char* text) : Variant(std::string(text)) {}  // NOLINT

  bool is_nil() const { return std::holds_alternative<std::monostate>(*this); }
};

struct ScriptField {
  std::string name;
  ScriptValue value;

  friend bool operator==(const ScriptField&, const ScriptField&) = default;
};

// For messages, such as "nil", "number", "Vec3" or, for a component,
// "Transform".
std::string_view TypeNameOf(const ScriptValue& value);

}  // namespace moengine

#endif  // MOENGINE_SCRIPT_SCRIPT_VALUE_H_
