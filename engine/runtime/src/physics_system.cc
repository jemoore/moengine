#include "moengine/runtime/physics_system.h"

#include <utility>

#include "moengine/core/check.h"
#include "moengine/runtime/fixed_clock.h"

namespace moengine {

PhysicsSystem::PhysicsSystem(PhysicsWorld::Options options)
    : options_(std::move(options)) {}

void PhysicsSystem::SceneChanged(Scene& scene) {
  world_ = std::make_unique<PhysicsWorld>(scene, options_);
}

Status PhysicsSystem::FixedUpdate(Scene& /*scene*/) {
  world().Step(kFixedDelta);
  return OkStatus();
}

PhysicsWorld& PhysicsSystem::world() {
  MO_CHECK(world_, "the system was not added to an engine");
  return *world_;
}

const PhysicsWorld& PhysicsSystem::world() const {
  MO_CHECK(world_, "the system was not added to an engine");
  return *world_;
}

}  // namespace moengine
