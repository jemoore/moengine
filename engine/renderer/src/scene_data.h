// What the passes that draw objects have in common. Matches scene_data.slang.

#ifndef MOENGINE_RENDERER_SRC_SCENE_DATA_H_
#define MOENGINE_RENDERER_SRC_SCENE_DATA_H_

#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <span>

#include "draw_list.h"
#include "gpu_assets.h"
#include "moengine/core/math.h"

namespace moengine {

struct DrawPush {
  uint32_t first_instance = 0;
  uint32_t shadow_view = 0;  // Only when drawing shadow maps.
};

struct SceneBuffers {
  nvrhi::BufferHandle frame;
  nvrhi::BufferHandle instances;
  // For each draw one after the other: which instance to draw, and its place in
  // material_overrides plus 1, or 0 to use the material as it is.
  nvrhi::BufferHandle instance_ids;
  nvrhi::BufferHandle material_overrides;  // MaterialFactors
  // The cascades, then the views of local lights.
  nvrhi::BufferHandle shadow_views;

  friend bool operator==(const SceneBuffers&, const SceneBuffers&) = default;
};

// Where the first sample of a pixel is, in pixels from its middle. Fixed by
// Vulkan's standard sample locations.
Vec2 FirstSampleOffset(uint32_t samples);

nvrhi::ShaderHandle CreateShader(nvrhi::IDevice* device, nvrhi::ShaderType type,
                                 std::span<const uint32_t> code);

// For meshes, as the shaders' VertexInput.
nvrhi::InputLayoutHandle CreateVertexLayout(nvrhi::IDevice* device);

// `state` has everything but the buffers of the mesh.
void DrawMeshBatch(nvrhi::ICommandList* commands, nvrhi::GraphicsState& state,
                   const GpuMesh& mesh, const DrawBatch& batch,
                   uint32_t shadow_view);

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_SCENE_DATA_H_
