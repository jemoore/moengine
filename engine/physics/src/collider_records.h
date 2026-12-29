// Reads from the scene which bodies there should be.

#ifndef MOENGINE_PHYSICS_SRC_COLLIDER_RECORDS_H_
#define MOENGINE_PHYSICS_SRC_COLLIDER_RECORDS_H_

#include <functional>
#include <optional>
#include <string_view>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/physics/components.h"
#include "moengine/physics/physics_world.h"
#include "moengine/reflect/references.h"
#include "moengine/scene/scene.h"

namespace moengine {

struct ColliderRecord {
  enum class Kind { kBox, kSphere, kCapsule, kMesh, kHull };

  Entity entity = kNullEntity;
  Kind kind = Kind::kBox;
  Vec3 size = Vec3(0);  // Sphere: the radius. Capsule: radius and height.
  AssetId mesh;
  Vec3 offset = Vec3(0);  // In the space of the collider.
  Trs body_from_collider;
  float friction = 0;
  float restitution = 0;
  int layer = 0;
  bool is_trigger = false;
  bool is_character = false;  // The capsule of a CharacterController.
};

// Whether the shape is the same, or differs only by rounding.
bool HasSameShape(const ColliderRecord& a, const ColliderRecord& b);

struct BodyRecord {
  Entity entity = kNullEntity;
  RigidBody settings;  // Static if the entity has no RigidBody.
  // In world space, without scale, exactly as in the scene. The rotation may
  // not have length 1.
  Trs pose;
  // If it has one and can be moved. The body is then kinematic.
  std::optional<CharacterController> character;
  std::vector<ColliderRecord> colliders;
};

// Receives why something about `entity` cannot be simulated.
using ReportProblem =
    std::function<void(Entity entity, std::string_view problem)>;

// In an order that depends only on what was done to the scene.
std::vector<BodyRecord> ReadBodies(const Scene& scene,
                                   const PhysicsLayers& layers,
                                   const ReportProblem& report);

}  // namespace moengine

#endif  // MOENGINE_PHYSICS_SRC_COLLIDER_RECORDS_H_
