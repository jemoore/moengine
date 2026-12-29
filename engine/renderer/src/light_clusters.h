// Finds which lights can reach which part of the view, so that each pixel has
// to look at only a few of them.

#ifndef MOENGINE_RENDERER_SRC_LIGHT_CLUSTERS_H_
#define MOENGINE_RENDERER_SRC_LIGHT_CLUSTERS_H_

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/renderer/render_scene.h"

namespace moengine {

// As in scene_data.slang. The view is split evenly across the picture, and by
// distance: the first slice ends at kFirstSlice meters, the last one starts at
// kLastSlice, and the others grow by the same factor each.
inline constexpr uint32_t kClusterColumns = 16;
inline constexpr uint32_t kClusterRows = 9;
inline constexpr uint32_t kClusterSlices = 24;
inline constexpr float kFirstSlice = 0.5f;
inline constexpr float kLastSlice = 500;
inline constexpr size_t kClusters =
    size_t{kClusterColumns} * kClusterRows * kClusterSlices;

struct LightClusters {
  // How many numbers of 32 bits each cluster has.
  uint32_t words = 0;
  // For each cluster, one bit for each light. Columns from the left change
  // fastest, then rows from the top, then slices from the camera.
  std::vector<uint32_t> masks;
};

// `aspect` is that of the camera's picture.
LightClusters BuildLightClusters(const RenderCamera& camera, float aspect,
                                 std::span<const RenderLocalLight> lights);

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_LIGHT_CLUSTERS_H_
