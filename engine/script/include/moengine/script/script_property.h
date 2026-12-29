// The properties that scripts declare, which the editor can change.

#ifndef MOENGINE_SCRIPT_SCRIPT_PROPERTY_H_
#define MOENGINE_SCRIPT_SCRIPT_PROPERTY_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/reflect/type_registry.h"
#include "moengine/scene/scene.h"
#include "moengine/script/scene_functions.h"
#include "moengine/script/script_value.h"

namespace moengine {

// For example `speed = { type = "float", default = 90, min = 0, max = 720 }`.
struct ScriptProperty {
  std::string name;
  std::string type;  // One of those in ScriptPropertyTypes.
  std::string doc;
  std::optional<double> min;  // Only for numbers, and inclusive.
  std::optional<double> max;
  ScriptValue default_value;
};

// Knows the types: "bool", "int", "float", "string", "vec2", "vec3", "vec4",
// "color", "entity" and "asset".
class ScriptPropertyTypes {
 public:
  ScriptPropertyTypes();

  // Reads the `properties` table of a script. The result is sorted by name.
  StatusOr<std::vector<ScriptProperty>> Parse(
      const ScriptValue& declaration, const ScriptContext& context) const;

  // From a ScriptEntry. Entities that do not exist become nil.
  StatusOr<ScriptValue> FromJson(const ScriptProperty& property,
                                 const Json& json, const Scene& scene) const;

  // Checks a value that a script provides, and converts it, for example from a
  // number without fraction to an integer.
  StatusOr<ScriptValue> FromScript(const ScriptProperty& property,
                                   const ScriptValue& value,
                                   const ScriptContext& context) const;

 private:
  StatusOr<const StructInfo*> FindType(std::string_view name) const;
  StatusOr<ScriptProperty> ParseOne(const std::string& name,
                                    const ScriptTable& declaration,
                                    const ScriptContext& context) const;
  StatusOr<ScriptValue> Convert(const ScriptProperty& property,
                                const Json& json, const Scene& scene) const;

  // Has a struct for each type, with the property as its only field.
  TypeRegistry types_;
};

}  // namespace moengine

#endif  // MOENGINE_SCRIPT_SCRIPT_PROPERTY_H_
