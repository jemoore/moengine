// Runs physics as part of the main loop.

#ifndef MOENGINE_RUNTIME_PHYSICS_SYSTEM_H_
#define MOENGINE_RUNTIME_PHYSICS_SYSTEM_H_

#include <memory>
#include <string_view>

#include "moengine/core/status.h"
#include "moengine/physics/physics_world.h"
#include "moengine/runtime/engine.h"
#include "moengine/scene/scene.h"

namespace moengine {

class PhysicsSystem : public System {
 public:
  // Each scene starts with these options.
  explicit PhysicsSystem(PhysicsWorld::Options options);

  std::string_view name() const override { return "physics"; }
  void SceneChanged(Scene& scene) override;
  Status FixedUpdate(Scene& scene) override;

  // That of the current scene. Only after the system was added to an engine.
  // Another scene has another world.
  PhysicsWorld& world();
  const PhysicsWorld& world() const;

 private:
  const PhysicsWorld::Options options_;
  std::unique_ptr<PhysicsWorld> world_;
};

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_PHYSICS_SYSTEM_H_
