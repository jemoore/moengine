// Moves a character: along walls, up steps and slopes, and with the ground.

#ifndef MOENGINE_PHYSICS_SRC_CHARACTER_H_
#define MOENGINE_PHYSICS_SRC_CHARACTER_H_

#include "jolt.h"
//
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <cstdint>
#include <optional>

#include "body_shapes.h"
#include "collider_records.h"
#include "moengine/core/math.h"
#include "moengine/physics/components.h"
#include "moengine/physics/physics_world.h"

namespace moengine {

// Only finds out where the character can go. A kinematic body follows it, so
// that contacts and queries notice the character.
class Character final : private JPH::CharacterContactListener {
 public:
  struct Options {
    ShapeRef shape;     // Of `collider`, in the space of the body.
    float padding = 0;  // How far to stay away from everything.
    float radius = 0;   // Of the capsule.
    JPH::ObjectLayer layer = 0;
    int collider_layer = 0;
    uint64_t serial = 0;  // Of the body. See SimulatedBody.
    Trs pose;
  };

  // `system`, `layers` and `memory` must outlive the character.
  Character(JPH::PhysicsSystem& system, const PhysicsLayers& layers,
            JPH::TempAllocator& memory, const Options& options);

  // For the next call of Move.
  void set_velocity(const Vec3& velocity) { wanted_velocity_ = velocity; }

  // Takes over the velocities of a character that this one replaces.
  void ContinueFrom(const Character& other) {
    wanted_velocity_ = other.wanted_velocity_;
    velocity_ = other.velocity_;
  }

  // Goes to another place at once, and finds out what is there. `body` is its
  // own, which it does not collide with.
  void Teleport(JPH::BodyID body, const Vec3& position);

  // Moves for `delta` seconds, and returns the new position.
  Vec3 Move(JPH::BodyID body, const CharacterController& settings,
            const Quat& rotation, const Vec3& gravity, float delta);

  // What it did in the last Move.
  const Vec3& velocity() const { return velocity_; }
  // Away from the ground that it stands on. Nothing if there is none, or if it
  // is too steep.
  std::optional<Vec3> GroundNormal() const;

 private:
  void SetRotation(const Quat& rotation);
  bool OnContactValidate(const JPH::CharacterVirtual* character,
                         const JPH::CharacterContact& contact) override;

  JPH::PhysicsSystem& system_;
  const PhysicsLayers& layers_;
  JPH::TempAllocator& memory_;
  const JPH::ObjectLayer layer_;
  const int collider_layer_;
  const float padding_;
  const float radius_;
  JPH::Ref<JPH::CharacterVirtual> jolt_;
  Vec3 wanted_velocity_ = Vec3(0);
  Vec3 velocity_ = Vec3(0);
};

}  // namespace moengine

#endif  // MOENGINE_PHYSICS_SRC_CHARACTER_H_
