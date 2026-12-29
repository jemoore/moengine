#include "light_clusters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace moengine {
namespace {

struct Sphere {
  Vec3 center = Vec3(0);
  float radius = 0;
};

// Around everything the light reaches.
Sphere ReachOf(const RenderLocalLight& light) {
  Sphere sphere = {.center = light.position, .radius = light.range};
  if (light.is_spot && light.outer_angle < std::numbers::pi_v<float> / 2) {
    const float cosine = std::cos(light.outer_angle);
    // A narrow cone fits into a sphere through its tip and its rim, and a wide
    // one into a sphere around its rim.
    const float along = light.outer_angle < std::numbers::pi_v<float> / 4
                            ? light.range / (2 * cosine)
                            : light.range * cosine;
    sphere.center += light.direction * along;
    sphere.radius = light.outer_angle < std::numbers::pi_v<float> / 4
                        ? along
                        : light.range * std::sin(light.outer_angle);
  }
  // The GPU may round differently at the borders of clusters.
  sphere.radius = sphere.radius * 1.01f + 1e-3f;
  return sphere;
}

// Where slice `i` starts, in meters from the camera.
float SliceStart(uint32_t i) {
  if (i == 0) return 0;
  if (i == kClusterSlices) return std::numeric_limits<float>::infinity();
  return kFirstSlice *
         std::pow(kLastSlice / kFirstSlice,
                  static_cast<float>(i - 1) / (kClusterSlices - 2));
}

struct Range {
  uint32_t first = 0;
  uint32_t end = 0;
};

// The borders between columns or rows: planes that contain the camera, or that
// are parallel to its direction.
template <uint32_t kCount>
class Borders {
 public:
  // `extent` is half the visible size, at a distance of 1 with perspective.
  Borders(float extent, bool orthographic) : orthographic_(orthographic) {
    for (uint32_t i = 0; i <= kCount; ++i) {
      places_[i] = extent * (2 * static_cast<float>(i) / kCount - 1);
    }
  }

  // Which ones a sphere touches. `side` is its center across the view, and
  // `distance` along it.
  Range Find(float side, float distance, float radius) const {
    Range range = {.first = kCount, .end = 0};
    for (uint32_t i = 0; i < kCount; ++i) {
      if (Beyond(i, side, distance) > -radius &&
          Beyond(i + 1, side, distance) < radius) {
        range.first = std::min(range.first, i);
        range.end = i + 1;
      }
    }
    return range;
  }

  // The smallest distance across the view from `side` to a cell, between two
  // distances from the camera.
  float Gap(uint32_t i, float side, float near, float far) const {
    if (orthographic_) near = far = 1;
    const float low = std::min(places_[i] * near, places_[i] * far);
    const float high = std::max(places_[i + 1] * near, places_[i + 1] * far);
    return std::max({low - side, side - high, 0.0f});
  }

 private:
  // How far a point is beyond a border.
  float Beyond(uint32_t i, float side, float distance) const {
    const float place = places_[i];
    if (orthographic_) return side - place;
    return (side - place * distance) / std::sqrt(1 + place * place);
  }

  const bool orthographic_;
  std::array<float, kCount + 1> places_{};
};

}  // namespace

LightClusters BuildLightClusters(const RenderCamera& camera, float aspect,
                                 std::span<const RenderLocalLight> lights) {
  LightClusters result;
  result.words = static_cast<uint32_t>((lights.size() + 31) / 32);
  result.masks.resize(kClusters * result.words);

  const bool orthographic =
      camera.settings.projection == Projection::kOrthographic;
  const float height = orthographic ? camera.settings.ortho_size
                                    : std::tan(camera.settings.fov / 2);
  const Borders<kClusterColumns> columns(height * aspect, orthographic);
  const Borders<kClusterRows> rows(height, orthographic);
  std::array<float, kClusterSlices + 1> slices{};
  for (uint32_t i = 0; i <= kClusterSlices; ++i) slices[i] = SliceStart(i);

  for (size_t light = 0; light < lights.size(); ++light) {
    const Sphere reach = ReachOf(lights[light]);
    const Vec3 center = camera.view_from_world * Vec4(reach.center, 1);
    const float radius = reach.radius;
    const float distance = -center.z;
    // Rows go down.
    const Range across = columns.Find(center.x, distance, radius);
    const Range down = rows.Find(-center.y, distance, radius);
    const uint32_t bit = 1u << (light % 32);
    for (uint32_t slice = 0; slice < kClusterSlices; ++slice) {
      const float near = slices[slice];
      const float far = std::min(slices[slice + 1], distance + radius);
      if (distance + radius < near || distance - radius > slices[slice + 1]) {
        continue;
      }
      const float gap_z = std::max({near - distance, distance - far, 0.0f});
      for (uint32_t row = down.first; row < down.end; ++row) {
        const float gap_y = rows.Gap(row, -center.y, near, far);
        for (uint32_t column = across.first; column < across.end; ++column) {
          const float gap_x = columns.Gap(column, center.x, near, far);
          if (gap_x * gap_x + gap_y * gap_y + gap_z * gap_z > radius * radius) {
            continue;
          }
          const size_t cluster =
              (size_t{slice} * kClusterRows + row) * kClusterColumns + column;
          result.masks[cluster * result.words + light / 32] |= bit;
        }
      }
    }
  }
  return result;
}

}  // namespace moengine
