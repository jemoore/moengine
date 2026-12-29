// Finds how much light from all around is blocked by what is close by.

#ifndef MOENGINE_RENDERER_SRC_OCCLUSION_PASS_H_
#define MOENGINE_RENDERER_SRC_OCCLUSION_PASS_H_

#include <nvrhi/nvrhi.h>

#include <cstdint>

#include "moengine/core/math.h"
#include "moengine/renderer/components.h"

namespace moengine {

class OcclusionPass {
 public:
  // `samples` per pixel of the depth and the normals is 1 or 4.
  OcclusionPass(nvrhi::IDevice* device, uint32_t samples);

  // False if the driver refused something. Then do not call Draw.
  bool is_usable() const;

  // Whether these settings have any effect.
  static bool IsNeeded(const Environment& environment);
  // How many pixels a texel of the result covers to each side.
  static uint32_t Scale(const Environment& environment);

  struct Maps {
    nvrhi::ITexture* occlusion = nullptr;  // 1 where nothing is in the way.
    nvrhi::ITexture* depth = nullptr;      // Of the same size.
  };
  // For a picture of this size. If `environment` needs no occlusion, the maps
  // have no meaning, but can be bound.
  Maps PrepareMaps(uint32_t width, uint32_t height,
                   const Environment& environment);

  // Fills the maps from the last call of PrepareMaps. `depth` is reversed, and
  // `normals` are those of the triangles in view space, octahedral.
  void Draw(nvrhi::ICommandList* commands, nvrhi::ITexture* depth,
            nvrhi::ITexture* normals, const Mat4& clip_from_view,
            const Environment& environment);

 private:
  void CreateMaps(uint32_t width, uint32_t height);
  void UpdateBindings(nvrhi::ITexture* depth, nvrhi::ITexture* normals);

  nvrhi::IDevice* const device_;
  const uint32_t samples_;
  nvrhi::BindingLayoutHandle copy_layout_;
  nvrhi::BindingLayoutHandle find_layout_;
  nvrhi::BindingLayoutHandle blur_layout_;
  nvrhi::ComputePipelineHandle copy_pipeline_;
  nvrhi::ComputePipelineHandle find_pipeline_;
  nvrhi::ComputePipelineHandle blur_pipeline_;

  // For the current size.
  nvrhi::TextureHandle depth_;
  nvrhi::TextureHandle normals_;
  nvrhi::TextureHandle noisy_;
  nvrhi::TextureHandle occlusion_;
  nvrhi::BindingSetHandle copy_bindings_;
  nvrhi::BindingSetHandle find_bindings_;
  nvrhi::BindingSetHandle blur_bindings_;
  // What copy_bindings_ was made for.
  nvrhi::TextureHandle bound_depth_;
  nvrhi::TextureHandle bound_normals_;
};

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_OCCLUSION_PASS_H_
