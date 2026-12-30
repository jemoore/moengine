// What the renderer needs to know about a scene: a copy, so that drawing does
// not depend on the scene staying as it is.

#ifndef MOENGINE_RENDERER_RENDER_SCENE_H_
#define MOENGINE_RENDERER_RENDER_SCENE_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/reflect/references.h"
#include "moengine/renderer/components.h"
#include "moengine/scene/scene.h"

namespace moengine {

inline constexpr uint32_t kMaxRenderSize = 8192;

struct RenderCamera {
  // Rotation and translation only.
  Mat4 view_from_world = Mat4(1);
  Camera settings;

  // `aspect` is width divided by height, and more than 0.
  Mat4 ClipFromView(float aspect) const;
};

// Nothing if the entity has no Camera, or no direction because its scale is 0.
std::optional<RenderCamera> CameraOf(const Scene& scene, Entity entity);

struct RenderObject {
  // Where it is from. Not needed for drawing.
  Entity entity = kNullEntity;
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

// A rectangle in front of the scene.
struct OverlayQuad {
  Vec2 min = Vec2(0);  // The top left corner. +Y is down.
  Vec2 max = Vec2(0);
  Vec2 uv_min = Vec2(0);
  Vec2 uv_max = Vec2(1);
  Color color;
  AssetId texture;        // Multiplied with the color. Nil for only the color.
  bool is_glyph = false;  // Takes its shape from the atlas, and no texture.
};

// How much of each pixel is covered by the shapes of letters. Never changed:
// new shapes come in a new atlas.
struct OverlayAtlas {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> pixels;
};

struct RenderOverlay {
  // The size of the picture that the quads were made for. It is stretched to
  // that of the target.
  Vec2 size = Vec2(0);
  std::vector<OverlayQuad> quads;  // From back to front.
  std::shared_ptr<const OverlayAtlas> atlas;
};

// For tools. Has the same width everywhere. What is behind an object is faint.
struct RenderLine {
  Vec3 from = Vec3(0);  // In world space.
  Vec3 to = Vec3(0);
  Color color;
};

struct RenderScene {
  // Nothing if the scene has no usable camera.
  std::optional<RenderCamera> camera;
  Environment environment;
  std::vector<RenderObject> objects;
  std::vector<RenderDirectionalLight> directional_lights;
  std::vector<RenderLocalLight> local_lights;
  // Lines and the overlay have exactly their colors, whatever the exposure is.
  std::vector<RenderLine> lines;
  RenderOverlay overlay;  // In front of the lines.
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
