// The components that the renderer draws.

#ifndef MOENGINE_RENDERER_COMPONENTS_H_
#define MOENGINE_RENDERER_COMPONENTS_H_

#include <vector>

#include "moengine/core/math.h"
#include "moengine/reflect/references.h"
#include "moengine/scene/component_registry.h"

namespace moengine {

struct MeshRenderer {
  AssetRef mesh;
  // By material slot of the mesh. Missing ones use a plain gray material.
  std::vector<AssetRef> materials;
  bool visible = true;
  bool cast_shadows = true;
  bool receive_shadows = true;
};

// Lights shine along the -Z axis of their entity.
struct DirectionalLight {
  Vec3 color = Vec3(1);  // Linear.
  float intensity = 3;   // Lux.
  bool cast_shadows = true;
};

struct PointLight {
  Vec3 color = Vec3(1);  // Linear.
  float intensity = 10;  // Candela.
  float range = 10;      // Meters. No light beyond it.
  bool cast_shadows = false;
};

struct SpotLight {
  Vec3 color = Vec3(1);  // Linear.
  float intensity = 10;  // Candela.
  float range = 10;      // Meters. No light beyond it.
  // Between the middle and the edge, in radians. Full light up to the inner
  // angle, and none beyond the outer one.
  float inner_angle = 0.35f;
  float outer_angle = 0.5f;
  bool cast_shadows = false;
};

inline constexpr float kMaxLightRange = 1e6f;
inline constexpr float kMaxLightIntensity = 1e9f;

void RegisterRendererComponents(ComponentRegistry& components);

}  // namespace moengine

#endif  // MOENGINE_RENDERER_COMPONENTS_H_
