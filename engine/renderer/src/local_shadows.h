// Shares one large shadow map, the atlas, among the point and spot lights.

#ifndef MOENGINE_RENDERER_SRC_LOCAL_SHADOWS_H_
#define MOENGINE_RENDERER_SRC_LOCAL_SHADOWS_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "draw_list.h"
#include "moengine/core/math.h"
#include "moengine/renderer/render_scene.h"

namespace moengine {

inline constexpr uint32_t kShadowAtlasSize = 4096;
inline constexpr uint32_t kMinShadowTile = 128;
inline constexpr uint32_t kMaxShadowTile = 1024;
// Each one draws the objects around a light again.
inline constexpr size_t kMaxLocalShadowViews = 256;
// Things closer to a light than this, in meters, cast no shadow.
inline constexpr float kLocalShadowNear = 0.02f;

// What a light sees in one direction, and its place in the atlas.
struct LocalShadowView {
  DrawView view;  // Perspective, with reversed depth.
  // In texels, from the top left.
  uint32_t x = 0;
  uint32_t y = 0;
  uint32_t size = 0;
  float half_extent = 0;  // Of the view, at a distance of 1.
  // Depth is this divided by the distance, plus a constant.
  float depth_scale = 0;
};

struct LocalShadow {
  size_t first_view = 0;
  // Six views, towards +X, -X, +Y, -Y, +Z and -Z. Otherwise one.
  bool is_cube = false;
};

struct LocalShadows {
  std::vector<LocalShadowView> views;
  // For each light. Nothing for those without shadows.
  std::vector<std::optional<LocalShadow>> lights;
  // How many lights should have shadows but found no place.
  size_t left_out = 0;
};

// Lights that look larger get more texels. If there are too many, all get
// fewer, and then the ones that look smallest get none. Leaves out lights that
// reach nothing visible. `aspect` is that of the camera's picture.
LocalShadows PlaceLocalShadows(const RenderCamera& camera, float aspect,
                               std::span<const RenderLocalLight> lights);

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_LOCAL_SHADOWS_H_
