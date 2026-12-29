// The components that physics simulates.

#ifndef MOENGINE_PHYSICS_COMPONENTS_H_
#define MOENGINE_PHYSICS_COMPONENTS_H_

#include <string>

#include "moengine/core/math.h"
#include "moengine/reflect/references.h"
#include "moengine/scene/component_registry.h"

namespace moengine {

enum class BodyType {
  kStatic,     // Never moves by itself.
  kKinematic,  // Moved by the game. Pushes dynamic bodies.
  kDynamic,    // Moved by physics. Must be a root entity.
};

struct AxisLocks {
  bool x = false;
  bool y = false;
  bool z = false;

  friend bool operator==(const AxisLocks&, const AxisLocks&) = default;
};

// Moves an entity as one rigid body, with the colliders of the entity and of
// everything below it that has no RigidBody of its own. Colliders without any
// RigidBody are static.
struct RigidBody {
  BodyType type = BodyType::kDynamic;
  float mass = 1;  // Kilograms.
  // How much of the velocity is lost per second.
  float linear_damping = 0.05f;
  float angular_damping = 0.05f;
  float gravity_scale = 1;
  AxisLocks lock_position;  // In world space.
  AxisLocks lock_rotation;
  // Keeps small, fast bodies from passing through thin walls. Slower.
  bool continuous = false;

  friend bool operator==(const RigidBody&, const RigidBody&) = default;
};

// What all colliders have:
//   offset       Of the shape, in the space of the entity.
//   friction     From 0. Two surfaces use the square root of the product.
//   restitution  How much bounces back, from 0 to 1. The larger one counts.
//   layer        Name of a layer of the project. See PhysicsLayers.
//   is_trigger   Reports what touches it, but stops nothing.

// Sizes are multiplied by the scale of the entity.
struct BoxCollider {
  Vec3 size = Vec3(1);  // From side to side.
  Vec3 offset = Vec3(0);
  float friction = 0.5f;
  float restitution = 0;
  std::string layer = "default";
  bool is_trigger = false;
};

// With uneven scale, the largest axis counts.
struct SphereCollider {
  float radius = 0.5f;
  Vec3 offset = Vec3(0);
  float friction = 0.5f;
  float restitution = 0;
  std::string layer = "default";
  bool is_trigger = false;
};

// Stands along the Y axis.
struct CapsuleCollider {
  float radius = 0.5f;
  float height = 2;  // Including both round ends.
  Vec3 offset = Vec3(0);
  float friction = 0.5f;
  float restitution = 0;
  std::string layer = "default";
  bool is_trigger = false;
};

struct MeshCollider {
  AssetRef mesh;
  // Uses the smallest convex shape around the mesh. Dynamic bodies need this,
  // and it is faster.
  bool convex = false;
  Vec3 offset = Vec3(0);
  float friction = 0.5f;
  float restitution = 0;
  std::string layer = "default";
  bool is_trigger = false;
};

// Lets the game move an entity like a person, who slides along walls and climbs
// steps, with PhysicsWorld::MoveCharacter. It is a capsule along the Y axis,
// and must be a root entity. Replaces a RigidBody. Colliders on the entity and
// below it move along, but only the capsule is stopped by anything.
struct CharacterController {
  // Multiplied by the scale of the entity, as for CapsuleCollider.
  float height = 1.8f;
  float radius = 0.3f;
  Vec3 offset = Vec3(0);
  float max_slope = 0.8727f;  // Radians. It cannot climb steeper ground.
  float step_height = 0.3f;   // Meters.
  float push_force = 500;     // The most it pushes with, in newtons.
  std::string layer = "default";
};

void RegisterPhysicsComponents(ComponentRegistry& components);

}  // namespace moengine

#endif  // MOENGINE_PHYSICS_COMPONENTS_H_
