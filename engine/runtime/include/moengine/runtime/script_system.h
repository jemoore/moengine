// Runs scripts as part of the main loop.

#ifndef MOENGINE_RUNTIME_SCRIPT_SYSTEM_H_
#define MOENGINE_RUNTIME_SCRIPT_SYSTEM_H_

#include <string_view>

#include "moengine/core/status.h"
#include "moengine/runtime/engine.h"
#include "moengine/runtime/fixed_clock.h"
#include "moengine/runtime/physics_system.h"
#include "moengine/scene/scene.h"
#include "moengine/script/script_runner.h"

namespace moengine {

// Add it to the engine after input and before physics, so that forces and
// velocities take effect in the same step.
class ScriptSystem : public System {
 public:
  // `runner` must outlive this.
  explicit ScriptSystem(ScriptRunner& runner) : runner_(runner) {}

  std::string_view name() const override { return "script"; }
  void SceneChanged(Scene& scene) override { runner_.SetScene(scene); }
  Status FixedUpdate(Scene& /*scene*/) override {
    runner_.FixedUpdate(kFixedDelta);
    return OkStatus();
  }
  Status Update(Scene& /*scene*/, const FrameTime& time) override {
    runner_.Update(time.delta);
    return OkStatus();
  }

 private:
  ScriptRunner& runner_;
};

// Tells scripts what touched in a step. Add it after physics.
class ContactSystem : public System {
 public:
  // Both must outlive this.
  ContactSystem(ScriptRunner& runner, const PhysicsSystem& physics)
      : runner_(runner), physics_(physics) {}

  std::string_view name() const override { return "contacts"; }
  Status FixedUpdate(Scene& /*scene*/) override {
    runner_.DeliverContacts(physics_.world().events());
    return OkStatus();
  }

 private:
  ScriptRunner& runner_;
  const PhysicsSystem& physics_;
};

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_SCRIPT_SYSTEM_H_
