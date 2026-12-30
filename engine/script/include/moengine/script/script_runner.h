// Runs the scripts of the entities in a scene.

#ifndef MOENGINE_SCRIPT_SCRIPT_RUNNER_H_
#define MOENGINE_SCRIPT_SCRIPT_RUNNER_H_

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/json.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/physics/physics_world.h"
#include "moengine/reflect/references.h"
#include "moengine/scene/scene.h"
#include "moengine/script/function_registry.h"
#include "moengine/script/scene_functions.h"
#include "moengine/script/script_vm.h"

namespace moengine {

// Creates an instance for each script of each entity, and calls its functions.
// They run in the order of the hierarchy, and then in that of the component.
//
// A script with an error is logged and stops; everything else continues.
class ScriptRunner {
 public:
  struct Source {
    std::string path;  // For messages, such as "scripts/player.lua".
    std::string text;
  };
  using ScriptLoader = std::function<StatusOr<Source>(const AssetRef& script)>;

  struct Options {
    Logger* logger = nullptr;  // Required.
    ScriptLoader load_script;  // Required.
    // See ScriptContext.
    std::function<StatusOr<AssetRef>(std::string_view path)> find_asset;
    std::function<StatusOr<std::shared_ptr<const Prefab>>(
        const AssetRef& asset)>
        load_prefab;
    // `logger` and `load_module` are set by the runner.
    ScriptVm::Options vm;
  };

  explicit ScriptRunner(Options options);
  ~ScriptRunner();
  ScriptRunner(const ScriptRunner&) = delete;
  ScriptRunner& operator=(const ScriptRunner&) = delete;

  // To add functions for scripts, before the first call of anything below. Has
  // those for math, scenes and timers from the start.
  FunctionRegistry& functions();
  // At any time.
  const FunctionRegistry& functions() const;

  // Ends all scripts, while the scene before still exists, and continues with
  // another one. The modules of the scripts keep their data.
  void SetScene(Scene& scene);

  // Before each step of physics.
  void FixedUpdate(float delta);
  // After each step, with PhysicsWorld::events().
  void DeliverContacts(std::span<const ContactEvent> events);
  // Once per frame. Also runs the timers.
  void Update(float delta);

  // For functions that call back later. Calling the result runs `function` in
  // the next Update, unless the script that runs now has ended by then. The
  // result must not outlive the runner.
  std::function<void()> CallLater(const ScriptFunction& function);

  // Reads a script again after its file has changed. Its instances keep their
  // data and get the new functions. If the new version has an error, returns
  // it, and the old version stays. For a module, does the same as ReloadAll.
  Status Reload(const AssetRef& script);

  // Reads all scripts and modules again, after a module has changed. Modules
  // lose their data.
  Status ReloadAll();

  // ---- For the console and agents -----------------------------------------

  // Runs an expression, such as "Time.now()", or statements, which can use
  // `return`. Returns the result as DescribeScriptValue does. Fails without a
  // scene. The scene may change.
  StatusOr<Json> Evaluate(std::string_view code);

  struct State {
    AssetRef script;
    bool has_failed = false;  // Because of an error, it does not run any more.
    Json fields;              // Of `self`, without functions.
  };
  // Of the scripts of an entity, in the order of the component.
  std::vector<State> StatesOf(Entity entity);

  ScriptVm& vm();

 private:
  class Impl;
  const std::unique_ptr<Impl> impl_;
};

}  // namespace moengine

#endif  // MOENGINE_SCRIPT_SCRIPT_RUNNER_H_
