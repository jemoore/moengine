// Draws the shadow maps.

#ifndef MOENGINE_RENDERER_SRC_SHADOW_PASS_H_
#define MOENGINE_RENDERER_SRC_SHADOW_PASS_H_

#include <nvrhi/nvrhi.h>

#include <array>
#include <span>

#include "gpu_assets.h"
#include "scene_data.h"
#include "shadow_cascades.h"

namespace moengine {

class ShadowPass {
 public:
  // `assets` must outlive this.
  ShadowPass(nvrhi::IDevice* device, GpuAssets& assets);

  // False if the driver refused something. Then do not call Draw.
  bool is_usable() const;

  // An array with a layer for each cascade. Tiny and without meaning until
  // `needed` is true for the first time, since full ones need 64 MB.
  nvrhi::ITexture* PrepareMap(nvrhi::ICommandList* commands, bool needed);

  // `lists` has the draws of each cascade. Their matrices are in `buffers`.
  void Draw(nvrhi::ICommandList* commands, const SceneBuffers& buffers,
            std::span<const DrawList, kShadowCascades> lists);

 private:
  void CreateMap(uint32_t size);

  nvrhi::IDevice* const device_;
  GpuAssets& assets_;
  nvrhi::BindingLayoutHandle layout_;
  nvrhi::GraphicsPipelineHandle opaque_pipeline_;
  nvrhi::GraphicsPipelineHandle masked_pipeline_;
  nvrhi::BindingSetHandle bindings_;
  SceneBuffers bound_;  // What bindings_ was made for.
  nvrhi::TextureHandle map_;
  std::array<nvrhi::FramebufferHandle, kShadowCascades> framebuffers_;
};

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_SHADOW_PASS_H_
