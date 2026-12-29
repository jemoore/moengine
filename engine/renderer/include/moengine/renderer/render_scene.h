// What the renderer needs to know about a scene: a copy, so that drawing does
// not depend on the scene staying as it is.

#ifndef MOENGINE_RENDERER_RENDER_SCENE_H_
#define MOENGINE_RENDERER_RENDER_SCENE_H_

#include <optional>
#include <unordered_map>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/reflect/references.h"
#include "moengine/renderer/components.h"
#include "moengine/scene/scene.h"

namespace moengine {

struct RenderCamera {
  // Rotation and translation only.
  Mat4 view_from_world = Mat4(1);
  Camera settings;

  // `aspect` is width divided by height, and more than 0.
  Mat4 ClipFromView(float aspect) const;
};

struct RenderObject {
  AssetId mesh;
  std::vector<AssetId> materials;  // By slot. Nil for the default material.
  std::vector<MaterialOverride> overrides;  // By slot. May be shorter.
  Mat4 world_from_object = Mat4(1);
  bool cast_shadows = true;
  bool receive_shadows = true;
};

struct RenderDirectionalLight {
  Vec3 direction = kWorldForward;  // In which the light travels.
  Vec3 illuminance = Vec3(0);      // Lux, for each color.
  // As in DirectionalLight.
  float angular_size = 0.0093f;
  bool cast_shadows = true;
  float shadow_distance = 100;
  float shadow_bias = 2;
};

// A point light, or a spot light if it has a cone.
struct RenderLocalLight {
  Vec3 position = Vec3(0);
  Vec3 intensity = Vec3(0);  // Candela, for each color.
  float range = 0;
  bool cast_shadows = false;
  float shadow_bias = 2;  // As in DirectionalLight.

  bool is_spot = false;
  Vec3 direction = kWorldForward;
  float inner_angle = 0;  // Not more than the outer one.
  float outer_angle = 0;
};

struct RenderScene {
  // Nothing if the scene has no usable camera.
  std::optional<RenderCamera> camera;
  Environment environment;
  std::vector<RenderObject> objects;
  std::vector<RenderDirectionalLight> directional_lights;
  std::vector<RenderLocalLight> local_lights;
};

// Changes in world space of where entities are drawn. Each also applies to
// everything below the entity, down to entities that have their own.
using DrawOffsets = std::unordered_map<Entity, Mat4>;

// Copies what is visible in principle, wherever the camera looks. The order is
// that of the hierarchy. Leaves out what cannot be drawn, such as lights
// without brightness and objects whose position is not a finite number.
RenderScene ExtractRenderScene(const Scene& scene,
                               const DrawOffsets& offsets = {});

}  // namespace moengine

#endif  // MOENGINE_RENDERER_RENDER_SCENE_H_
