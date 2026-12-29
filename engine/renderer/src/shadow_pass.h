// Draws the shadow maps.

#ifndef MOENGINE_RENDERER_SRC_SHADOW_PASS_H_
#define MOENGINE_RENDERER_SRC_SHADOW_PASS_H_

#include <nvrhi/nvrhi.h>

#include <array>
#include <span>

#include "gpu_assets.h"
#include "local_shadows.h"
#include "scene_data.h"
#include "shadow_cascades.h"

namespace moengine {

class ShadowPass {
 public:
  // `assets` must outlive this.
  ShadowPass(nvrhi::IDevice* device, GpuAssets& assets);

  // False if the driver refused something. Then do not call Draw.
  bool is_usable() const;

  struct Maps {
    nvrhi::ITexture* cascades = nullptr;  // An array with a layer for each.
    nvrhi::ITexture* atlas = nullptr;     // For local lights.
  };
  // A map is tiny and without meaning until it is needed for the first time,
  // since each full one takes 64 MB.
  Maps PrepareMaps(nvrhi::ICommandList* commands, bool needs_cascades,
                   bool needs_atlas);

  // With the draws of each cascade.
  void DrawCascades(nvrhi::ICommandList* commands, const SceneBuffers& buffers,
                    std::span<const DrawList, kShadowCascades> lists);
  // With the draws of each view.
  void DrawAtlas(nvrhi::ICommandList* commands, const SceneBuffers& buffers,
                 std::span<const LocalShadowView> views,
                 std::span<const DrawList> lists);

 private:
  void CreateCascades(uint32_t size);
  void CreateAtlas(uint32_t size);
  void UpdateBindings(const SceneBuffers& buffers);
  // `state` has the framebuffer and the viewport.
  void DrawView(nvrhi::ICommandList* commands, nvrhi::GraphicsState& state,
                const DrawList& list, uint32_t shadow_view);
  void CreateMap(uint32_t size);

  nvrhi::IDevice* const device_;
  GpuAssets& assets_;
  nvrhi::BindingLayoutHandle layout_;
  nvrhi::GraphicsPipelineHandle opaque_pipeline_;
  nvrhi::GraphicsPipelineHandle masked_pipeline_;
  nvrhi::BindingSetHandle bindings_;
  SceneBuffers bound_;  // What bindings_ was made for.
  nvrhi::TextureHandle cascades_;
  std::array<nvrhi::FramebufferHandle, kShadowCascades> cascade_framebuffers_;
  nvrhi::TextureHandle atlas_;
  nvrhi::FramebufferHandle atlas_framebuffer_;
};

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_SHADOW_PASS_H_
