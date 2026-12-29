// Places the shadow maps of a directional light. Each of them, called a
// cascade, covers a part of the view, with the finest one closest to the
// camera.

#ifndef MOENGINE_RENDERER_SRC_SHADOW_CASCADES_H_
#define MOENGINE_RENDERER_SRC_SHADOW_CASCADES_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "draw_list.h"
#include "moengine/core/math.h"
#include "moengine/renderer/render_scene.h"

namespace moengine {

inline constexpr size_t kShadowCascades = 4;
inline constexpr uint32_t kShadowMapSize = 2048;
// The widest that shadows can blur, in texels.
inline constexpr float kMaxShadowBlur = 64;
// Objects farther from what is visible, towards the light, cast no shadow.
inline constexpr float kShadowCasterDistance = 1000;

struct ShadowCascade {
  DrawView view;  // From the light. Orthographic, with reversed depth.
  // Distances from the camera along its direction of view, in meters. From
  // `blend_start` to `end`, shadows fade into those of the next cascade.
  float blend_start = 0;
  float end = 0;
  float texel_size = 0;   // Meters.
  float depth_range = 0;  // Meters between depths 0 and 1.
};

using ShadowCascades = std::array<ShadowCascade, kShadowCascades>;

// `aspect` is that of the camera's picture. Moving or turning the camera moves
// a cascade by whole texels only, so the edges of shadows stay as they are.
// Nothing if the light has no shadows within the view.
std::optional<ShadowCascades> FitShadowCascades(
    const RenderCamera& camera, float aspect,
    const RenderDirectionalLight& light);

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_SHADOW_CASCADES_H_
