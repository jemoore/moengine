// Creates Jolt's shapes from colliders.

#ifndef MOENGINE_PHYSICS_SRC_BODY_SHAPES_H_
#define MOENGINE_PHYSICS_SRC_BODY_SHAPES_H_

#include "jolt.h"
//
#include <Jolt/Physics/Collision/Shape/Shape.h>

#include <map>
#include <span>
#include <tuple>

#include "collider_records.h"
#include "moengine/core/status.h"
#include "moengine/physics/physics_world.h"

namespace moengine {

using ShapeRef = JPH::RefConst<JPH::Shape>;

// How far a character stays away from everything, in meters. Its shape is
// smaller by this, so that it seems to touch the ground.
float CharacterPadding(const ColliderRecord& collider);

// After scaling.
float CapsuleRadius(const ColliderRecord& collider);

class BodyShapes {
 public:
  explicit BodyShapes(PhysicsWorld::AssetLoader load_asset)
      : load_asset_(std::move(load_asset)) {}

  // In the space of the body. With `weightless`, it has next to no influence on
  // the mass and balance of a body that has other shapes too.
  StatusOr<ShapeRef> Build(const ColliderRecord& collider, bool weightless);

  void Forget(const AssetId& mesh);

 private:
  using MeshKey = std::tuple<AssetId, bool, bool>;  // Hull, weightless.

  StatusOr<ShapeRef> BuildUnplaced(const ColliderRecord& collider,
                                   bool weightless);
  const StatusOr<ShapeRef>& FindMesh(const AssetId& id, bool hull,
                                     bool weightless);
  StatusOr<ShapeRef> LoadMesh(const AssetId& id, bool hull, bool weightless);

  const PhysicsWorld::AssetLoader load_asset_;
  std::map<MeshKey, StatusOr<ShapeRef>> meshes_;  // Without scale.
};

// Joins shapes to one, in which GetSubShapeIndexFromID tells them apart if
// there are several.
StatusOr<ShapeRef> JoinShapes(std::span<const ShapeRef> shapes);

}  // namespace moengine

#endif  // MOENGINE_PHYSICS_SRC_BODY_SHAPES_H_
