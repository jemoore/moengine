// Simple shapes as meshes, so that a game can be built without other programs.

#ifndef MOENGINE_EDITOR_SHAPE_H_
#define MOENGINE_EDITOR_SHAPE_H_

#include "moengine/assets/mesh.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/reflect/type_registry.h"

namespace moengine {

enum class ShapeKind {
  kBox,
  kSphere,
  kCylinder,
  kCone,
  kCapsule,
  kPlane,
  kRing,
};

// The content of a .mesh.json file. The middle is at the origin.
struct Shape {
  ShapeKind shape = ShapeKind::kBox;
  // Of the smallest box around it. A plane has no height.
  Vec3 size = Vec3(1);
  float bevel = 0;  // The radius of the edges of a box.
  float top = 0;    // How wide the top of a cone is, if the bottom is 1.
  int segments = 32;
  bool smooth = true;
};

void RegisterShapeTypes(TypeRegistry& types);

// The fields must be within their ranges. Fails if they do not fit together,
// such as a bevel that is larger than the box.
StatusOr<Mesh> BuildShape(const Shape& shape);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SHAPE_H_
