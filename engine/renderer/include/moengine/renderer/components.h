// The components that the renderer draws.

#ifndef MOENGINE_RENDERER_COMPONENTS_H_
#define MOENGINE_RENDERER_COMPONENTS_H_

#include <optional>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/reflect/references.h"
#include "moengine/scene/component_registry.h"

namespace moengine {

enum class Projection { kPerspective, kOrthographic };

// How light of any brightness is mapped to what a display can show.
enum class Tonemapper {
  kNeutral,  // Khronos PBR Neutral: keeps the colors of materials.
  kAces,     // Like film, with more contrast.
  kNone,     // Cuts off everything above 1.
};

// Looks along the -Z axis of its entity, with +Y up. Scale has no effect.
struct Camera {
  Projection projection = Projection::kPerspective;
  float fov = 1.0472f;      // Vertical, in radians. For kPerspective.
  float ortho_size = 5;     // Half the visible height, for kOrthographic.
  float near_plane = 0.1f;  // Meters. Nothing closer is visible.
  float exposure = 0;       // Each step of 1 doubles the brightness.
  Tonemapper tonemapper = Tonemapper::kNeutral;
  int priority = 0;  // The camera with the highest one is used.
};

// Light from all around. A scene uses the first one in its hierarchy.
struct Environment {
  AssetRef hdri;       // Without one, a neutral gradient is used.
  float rotation = 0;  // Around +Y, in radians.
  float intensity = 1;
  bool sky_visible = true;  // Otherwise the background is black.

  // Darkens light from all around where something close by blocks it, such as
  // in corners.
  bool occlusion = true;
  float occlusion_radius = 0.5f;  // How far it looks, in meters.
  float occlusion_strength = 1;   // From 0 to 1.
  // Four times the work, for finer detail.
  bool occlusion_full_resolution = false;
};

// Replaces parameters of a material for one object. What has no value stays as
// in the material. The meaning is that of the same field in Material.
struct MaterialOverride {
  std::optional<Color> base_color;
  std::optional<float> metallic;
  std::optional<float> roughness;
  std::optional<float> normal_strength;
  std::optional<float> occlusion_strength;
  std::optional<Vec3> emissive;
  std::optional<float> emissive_strength;
  std::optional<float> alpha_cutoff;

  friend bool operator==(const MaterialOverride&,
                         const MaterialOverride&) = default;
};

struct MeshRenderer {
  AssetRef mesh;
  // By material slot of the mesh. Missing ones use a plain gray material.
  std::vector<AssetRef> materials;
  // By material slot as well. Cheap to change in every frame.
  std::vector<MaterialOverride> overrides;
  bool visible = true;
  bool cast_shadows = true;
  bool receive_shadows = true;
};

// Lights shine along the -Z axis of their entity.
struct DirectionalLight {
  Vec3 color = Vec3(1);  // Linear.
  float intensity = 3;   // Lux.
  // How large it looks, in radians. Larger lights have softer shadows. By
  // default that of the sun.
  float angular_size = 0.0093f;
  // Only one light has shadows: the first one in the hierarchy with this set.
  bool cast_shadows = true;
  float shadow_distance = 100;  // From the camera, in meters.
  // Raise it if surfaces show dark speckles. Lower it if thin things lose their
  // shadows. In texels of the shadow map.
  float shadow_bias = 2;
};

struct PointLight {
  Vec3 color = Vec3(1);  // Linear.
  float intensity = 10;  // Candela.
  float range = 10;      // Meters. No light beyond it.
  bool cast_shadows = false;
  float shadow_bias = 2;  // As for DirectionalLight.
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
  float shadow_bias = 2;  // As for DirectionalLight.
};

// What an orthographic camera sees ends at this distance, in meters.
inline constexpr float kOrthographicDepth = 10'000;

inline constexpr float kMaxLightRange = 1e6f;
inline constexpr float kMaxLightIntensity = 1e9f;

void RegisterRendererComponents(ComponentRegistry& components);

}  // namespace moengine

#endif  // MOENGINE_RENDERER_COMPONENTS_H_
