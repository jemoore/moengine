// The components that every entity has.

#ifndef MOENGINE_SCENE_COMPONENTS_H_
#define MOENGINE_SCENE_COMPONENTS_H_

#include <string>
#include <vector>

#include "moengine/core/math.h"

namespace moengine {

struct Name {
  std::string name;  // Need not be unique.
  std::vector<std::string> tags;

  friend bool operator==(const Name&, const Name&) = default;
};

// Relative to the parent.
struct Transform {
  Vec3 position = Vec3(0.0f);
  Quat rotation = glm::identity<Quat>();
  Vec3 scale = Vec3(1.0f);

  friend bool operator==(const Transform&, const Transform&) = default;
};

}  // namespace moengine

#endif  // MOENGINE_SCENE_COMPONENTS_H_
