// Draws the UI of the game in front of the picture.

#ifndef MOENGINE_RENDERER_SRC_OVERLAY_PASS_H_
#define MOENGINE_RENDERER_SRC_OVERLAY_PASS_H_

#include <nvrhi/nvrhi.h>

#include <memory>
#include <unordered_map>

#include "gpu_assets.h"
#include "moengine/renderer/render_scene.h"

namespace moengine {

class OverlayPass {
 public:
  // `assets` must outlive this.
  OverlayPass(nvrhi::IDevice* device, GpuAssets& assets);

  // False if the driver refused something. Then do not call Draw.
  bool is_usable() const;

  void Draw(nvrhi::ICommandList* commands, const RenderOverlay& overlay,
            nvrhi::IFramebuffer* target);

 private:
  void PreparePipeline(const nvrhi::FramebufferInfoEx& info);
  void UploadAtlas(nvrhi::ICommandList* commands,
                   const std::shared_ptr<const OverlayAtlas>& atlas);
  // For drawing with this texture.
  nvrhi::IBindingSet* FindBindings(nvrhi::ITexture* image);

  nvrhi::IDevice* const device_;
  GpuAssets& assets_;
  nvrhi::BindingLayoutHandle layout_;
  nvrhi::ShaderHandle vertex_shader_;
  nvrhi::ShaderHandle pixel_shader_;
  nvrhi::SamplerHandle sampler_;
  nvrhi::GraphicsPipelineHandle pipeline_;
  nvrhi::Format format_ = nvrhi::Format::UNKNOWN;  // That of `pipeline_`.

  nvrhi::BufferHandle quads_;
  std::shared_ptr<const OverlayAtlas> uploaded_atlas_;
  nvrhi::TextureHandle atlas_;
  // By texture. For the current buffer and atlas, and only of the last frame.
  std::unordered_map<nvrhi::ITexture*, nvrhi::BindingSetHandle> bindings_;
};

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_OVERLAY_PASS_H_
