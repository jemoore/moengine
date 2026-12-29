#include "shadow_cascades.h"

#include <algorithm>
#include <cmath>

namespace moengine {
namespace {

using DVec3 = glm::dvec3;
using DMat3 = glm::dmat3;

// Between evenly spaced ends (0) and ends with even ratios (1).
constexpr float kLogarithmicShare = 0.75f;
// The part of a cascade that also shows the next one.
constexpr float kBlend = 0.1f;
// Texels next to the edge that shadows may need although they are not visible:
// for blurring, for the bias, and for rounding.
constexpr float kMargin = kMaxShadowBlur + 12;

struct Sphere {
  float distance = 0;  // Of its center from the camera.
  float radius = 0;
};

// The smallest sphere around the part of the view between two distances. Does
// not depend on where the camera looks.
Sphere FitSphere(const Camera& camera, float aspect, float start, float end) {
  if (camera.projection == Projection::kOrthographic) {
    const float corner = camera.ortho_size * std::hypot(1.0f, aspect);
    return {.distance = (start + end) / 2,
            .radius = std::hypot((end - start) / 2, corner)};
  }
  // A corner of the view is this far from the middle, at a distance of 1.
  const float corner = std::tan(camera.fov / 2) * std::hypot(1.0f, aspect);
  const float distance =
      std::min((start + end) / 2 * (1 + corner * corner), end);
  return {.distance = distance,
          .radius = std::hypot(end - distance, end * corner)};
}

// The columns are the right, up and back of a view along `direction`.
DMat3 LightAxes(const DVec3& direction) {
  const DVec3 back = -glm::normalize(direction);
  const DVec3 up = std::abs(back.y) < 0.99 ? DVec3(0, 1, 0) : DVec3(0, 0, 1);
  const DVec3 right = glm::normalize(glm::cross(up, back));
  return {right, glm::cross(back, right), back};
}

}  // namespace

std::optional<ShadowCascades> FitShadowCascades(
    const RenderCamera& camera, float aspect,
    const RenderDirectionalLight& light) {
  const float near_plane = camera.settings.near_plane;
  const float range = light.shadow_distance;
  if (!light.cast_shadows || !std::isfinite(range) || range <= near_plane) {
    return std::nullopt;
  }
  const DMat3 axes = LightAxes(light.direction);
  const glm::dmat4 world_from_camera =
      glm::inverse(glm::dmat4(camera.view_from_world));

  ShadowCascades cascades;
  float start = near_plane;
  float blend_start = near_plane;
  for (size_t i = 0; i < cascades.size(); ++i) {
    const float share =
        static_cast<float>(i + 1) / static_cast<float>(cascades.size());
    const float end = glm::mix(near_plane + (range - near_plane) * share,
                               near_plane * std::pow(range / near_plane, share),
                               kLogarithmicShare);
    // The previous cascade already fades into this one.
    const Sphere sphere = FitSphere(camera.settings, aspect, blend_start, end);

    constexpr float kSize = kShadowMapSize;
    const float half_size = sphere.radius / (1 - 2 * kMargin / kSize);
    const float texel = 2 * half_size / kSize;
    // Far from the origin, a float cannot hold a whole number of texels.
    const DVec3 center =
        glm::transpose(axes) *
        DVec3(world_from_camera * glm::dvec4(0, 0, -sphere.distance, 1));
    const DVec3 snapped = glm::floor(center / static_cast<double>(texel)) *
                          static_cast<double>(texel);

    ShadowCascade& cascade = cascades[i];
    cascade.view.view_from_world = Mat4(glm::transpose(axes));
    cascade.view.view_from_world[3] = Vec4(Vec3(-snapped), 1);
    // One texel more, because of the rounding.
    const float behind = sphere.radius + texel;
    const float ahead = sphere.radius + kShadowCasterDistance;
    cascade.view.clip_from_view =
        OrthographicReversedZ(half_size, 1, -ahead, behind);
    cascade.depth_range = ahead + behind;
    cascade.texel_size = texel;
    cascade.end = end;
    blend_start = end - (end - start) * kBlend;
    cascade.blend_start = blend_start;
    start = end;
  }
  return cascades;
}

}  // namespace moengine
