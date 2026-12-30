// The files of scripts, which are classes whose instances belong to entities.

#ifndef MOENGINE_SCRIPT_SRC_SCRIPT_CLASSES_H_
#define MOENGINE_SCRIPT_SRC_SCRIPT_CLASSES_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/status.h"
#include "moengine/reflect/references.h"
#include "moengine/scene/entity.h"
#include "moengine/script/scene_functions.h"
#include "moengine/script/script_property.h"
#include "moengine/script/script_runner.h"
#include "moengine/script/script_value.h"
#include "moengine/script/script_vm.h"

namespace moengine {

enum class ScriptCallback : uint8_t {
  kStart,
  kUpdate,
  kFixedUpdate,
  kCollisionEnter,
  kCollisionExit,
  kTriggerEnter,
  kTriggerExit,
  kDestroy,
};
inline constexpr auto kScriptCallbackNames = std::to_array<std::string_view>(
    {"on_start", "on_update", "on_fixed_update", "on_collision_enter",
     "on_collision_exit", "on_trigger_enter", "on_trigger_exit", "on_destroy"});

struct ScriptClass {
  std::string path;
  bool usable = false;  // Whether it was ever loaded without an error.
  std::array<bool, kScriptCallbackNames.size()> has = {};
  std::vector<ScriptProperty> properties;

  bool Has(ScriptCallback callback) const {
    return has.at(static_cast<size_t>(callback));
  }
};

class ScriptClasses {
 public:
  // All of them must outlive this.
  ScriptClasses(ScriptVm& vm, const ScriptContext& context,
                const ScriptRunner::ScriptLoader& load);

  // Loads the script if this is the first time. The error of that is returned
  // only once; after that, the class is just not usable. The address stays the
  // same.
  StatusOr<const ScriptClass*> Get(const AssetRef& script);

  // Loads the script again. If that fails, it stays as it was.
  Status Reload(const AssetRef& script);

  const std::map<AssetId, ScriptClass>& all() const { return classes_; }

  // Creates an instance, which has `values` as fields.
  StatusOr<ScriptObject> Create(const AssetRef& script, Entity entity,
                                ScriptTable values);
  // Sets fields of an instance.
  Status SetFields(const ScriptObject& instance, ScriptTable values);
  // The same, but only those that it does not have.
  Status AddFields(const ScriptObject& instance, ScriptTable values);

  Status Call(const ScriptObject& instance, ScriptCallback callback,
              const ScriptValue& argument);

  // A copy with only nil, booleans, numbers, strings, userdata, and lists and
  // tables of them. Everything else becomes a text.
  StatusOr<ScriptValue> Describe(const ScriptValue& value);
  // Calls a function, and returns the same for its result.
  StatusOr<ScriptValue> Evaluate(const ScriptFunction& chunk);

  const ScriptPropertyTypes& property_types() const { return types_; }

 private:
  Status Load(const AssetRef& script, ScriptClass& target);

  ScriptVm& vm_;
  const ScriptContext& context_;
  const ScriptRunner::ScriptLoader& load_;
  const ScriptPropertyTypes types_;
  std::map<AssetId, ScriptClass> classes_;

  // Functions of the Lua code in the source file.
  std::map<std::string, ScriptFunction, std::less<>> lua_;
};

}  // namespace moengine

#endif  // MOENGINE_SCRIPT_SRC_SCRIPT_CLASSES_H_
