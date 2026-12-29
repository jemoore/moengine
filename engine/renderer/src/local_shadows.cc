#include "local_shadows.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>

namespace moengine {
namespace {

// Wider than this, in radians from the middle, a single view would get too
// coarse, and at 90 degrees it is impossible.
constexpr float kWidestSingleView = 1.05f;

// How far shadows look to each side, as in local_shadow.slang: this share of
// half the view, but at least this many texels.
constexpr float kBlur = 0.01f;
constexpr float kMinBlurTexels = 1.5f;

struct Candidate {
  size_t light = 0;
  float importance = 0;
  uint32_t tile = 0;  // Size in texels.
  bool is_cube = false;

  size_t ViewCount() const { return is_cube ? 6 : 1; }
  // In units of the smallest tile.
  size_t Area() const {
    const size_t side = tile / kMinShadowTile;
    return side * side * ViewCount();
  }
};

// How large the reach of a light looks: 1 if it is as high as the picture.
float SizeInPicture(const RenderCamera& camera, const RenderLocalLight& light) {
  if (camera.settings.projection == Projection::kOrthographic) {
    return light.range / camera.settings.ortho_size;
  }
  const Vec3 center = camera.view_from_world * Vec4(light.position, 1);
  const float distance = glm::length(center);
  // The camera is inside.
  if (distance <= light.range) return std::numeric_limits<float>::infinity();
  // Both are at most kMaxLightRange, whose square still fits.
  const float edge =
      std::sqrt((distance - light.range) * (distance + light.range));
  return light.range / (edge * std::tan(camera.settings.fov / 2));
}

bool MayBeSeen(const Mat4& clip_from_world, const RenderLocalLight& light) {
  return MayBeVisible({.min = light.position - light.range,
                       .max = light.position + light.range},
                      clip_from_world);
}

// Places tiles, from large to small, along a curve that fills the atlas without
// gaps: each group of four lies in a square.
class Atlas {
 public:
  void Place(LocalShadowView& view, uint32_t size) {
    view.size = size;
    view.x = EvenBits(used_) * kMinShadowTile;
    view.y = EvenBits(used_ >> 1) * kMinShadowTile;
    const uint32_t side = size / kMinShadowTile;
    used_ += side * side;
  }

 private:
  static uint32_t EvenBits(uint32_t value) {
    uint32_t result = 0;
    for (uint32_t bit = 0; bit < 16; ++bit) {
      result |= ((value >> (2 * bit)) & 1) << bit;
    }
    return result;
  }

  uint32_t used_ = 0;
};

// Of a view with +Y up and looking along -Z. `up` must not be parallel.
Mat4 LookAlong(const Vec3& position, const Vec3& direction, const Vec3& up) {
  const Vec3 back = -direction;
  const Vec3 right = glm::normalize(glm::cross(up, back));
  const Mat3 view = glm::transpose(Mat3(right, glm::cross(back, right), back));
  Mat4 result(view);
  result[3] = Vec4(-(view * position), 1);
  return result;
}

LocalShadowView ViewOf(const RenderLocalLight& light, const Vec3& direction,
                       const Vec3& up, float extent, uint32_t size) {
  LocalShadowView view;
  // Room beside what the light reaches, for the blur and the bias.
  const float texels = static_cast<float>(size);
  const float margin = std::max(kBlur, 2 * kMinBlurTexels / texels) +
                       2 * (light.shadow_bias + 2) / texels;
  view.half_extent = extent / (1 - std::min(margin, 0.5f));
  const float range = light.range;
  view.depth_scale = kLocalShadowNear * range / (range - kLocalShadowNear);
  view.view.view_from_world = LookAlong(light.position, direction, up);
  // Unlike PerspectiveReversedZ, this ends where the light does, so that
  // objects behind that are not drawn.
  Mat4 projection(0);
  projection[0][0] = 1 / view.half_extent;
  projection[1][1] = 1 / view.half_extent;
  projection[2][3] = -1;
  projection[2][2] = kLocalShadowNear / (range - kLocalShadowNear);
  projection[3][2] = view.depth_scale;
  view.view.clip_from_view = projection;
  return view;
}

}  // namespace

LocalShadows PlaceLocalShadows(const RenderCamera& camera, float aspect,
                               std::span<const RenderLocalLight> lights) {
  LocalShadows result;
  result.lights.resize(lights.size());
  const Mat4 clip_from_world =
      camera.ClipFromView(aspect) * camera.view_from_world;
  std::vector<Candidate> candidates;
  for (size_t i = 0; i < lights.size(); ++i) {
    const RenderLocalLight& light = lights[i];
    if (!light.cast_shadows || light.range <= 2 * kLocalShadowNear ||
        !MayBeSeen(clip_from_world, light)) {
      continue;
    }
    const float importance = SizeInPicture(camera, light);
    const float wanted = std::clamp<float>(importance * kMaxShadowTile,
                                           kMinShadowTile, kMaxShadowTile);
    candidates.push_back(
        {.light = i,
         .importance = importance,
         .tile = std::bit_ceil(static_cast<uint32_t>(wanted)),
         .is_cube = !light.is_spot || light.outer_angle > kWidestSingleView});
  }
  std::ranges::stable_sort(candidates, std::ranges::greater(),
                           &Candidate::importance);

  // The least important ones go if there are too many views in any case.
  size_t views = 0;
  size_t kept = 0;
  while (kept < candidates.size() &&
         views + candidates[kept].ViewCount() <= kMaxLocalShadowViews) {
    views += candidates[kept++].ViewCount();
  }
  result.left_out = candidates.size() - kept;
  candidates.resize(kept);
  // At the smallest size, that many always fit.
  constexpr size_t kTiles = kShadowAtlasSize / kMinShadowTile;
  static_assert(kMaxLocalShadowViews <= kTiles * kTiles);
  const auto area = [&] {
    size_t sum = 0;
    for (const Candidate& candidate : candidates) sum += candidate.Area();
    return sum;
  };
  while (area() > kTiles * kTiles) {
    for (Candidate& candidate : candidates) {
      candidate.tile = std::max(candidate.tile / 2, kMinShadowTile);
    }
  }

  // Already from large to small, as the atlas needs it.
  Atlas atlas;
  for (const Candidate& candidate : candidates) {
    const RenderLocalLight& light = lights[candidate.light];
    result.lights[candidate.light] = {.first_view = result.views.size(),
                                      .is_cube = candidate.is_cube};
    const auto add = [&](const Vec3& direction, const Vec3& up, float extent) {
      LocalShadowView view =
          ViewOf(light, direction, up, extent, candidate.tile);
      atlas.Place(view, candidate.tile);
      result.views.push_back(view);
    };
    if (candidate.is_cube) {
      for (const Vec3 axis : {Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1)}) {
        const Vec3 up = axis.y > 0 ? Vec3(0, 0, 1) : Vec3(0, 1, 0);
        add(axis, up, 1);
        add(-axis, up, 1);
      }
    } else {
      const Vec3 up =
          std::abs(light.direction.y) < 0.99f ? Vec3(0, 1, 0) : Vec3(0, 0, 1);
      add(light.direction, up, std::tan(light.outer_angle));
    }
  }
  return result;
}

}  // namespace moengine
