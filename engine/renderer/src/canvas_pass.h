// Draws a Canvas, whose views have been drawn before.

#ifndef MOENGINE_RENDERER_SRC_CANVAS_PASS_H_
#define MOENGINE_RENDERER_SRC_CANVAS_PASS_H_

#include <nvrhi/nvrhi.h>

#include <memory>
#include <span>
#include <unordered_map>

#include "gpu_assets.h"
#include "moengine/renderer/canvas.h"

namespace moengine {

class CanvasPass {
 public:
  // `assets` must outlive this.
  CanvasPass(nvrhi::IDevice* device, GpuAssets& assets);

  // False if the driver refused something. Then do not call Draw.
  bool is_usable() const;

  // `views` are the pictures of Canvas::views.
  void Draw(nvrhi::ICommandList* commands, const Canvas& canvas,
            std::span<const nvrhi::TextureHandle> views,
            nvrhi::IFramebuffer* target);

 private:
  struct Image {
    std::shared_ptr<const CanvasImage>
        source;  // So that its address is unique.
    nvrhi::TextureHandle texture;
    bool is_used = false;  // By the current canvas.
  };

  void PreparePipeline(const nvrhi::FramebufferInfoEx& info);
  void UploadBuffers(nvrhi::ICommandList* commands, const Canvas& canvas);
  void UploadImages(nvrhi::ICommandList* commands, const Canvas& canvas);
  // Null if there is nothing to draw (yet).
  nvrhi::ITexture* FindTexture(const CanvasSource& source,
                               std::span<const nvrhi::TextureHandle> views);
  nvrhi::IBindingSet* FindBindings(nvrhi::ITexture* texture);

  nvrhi::IDevice* const device_;
  GpuAssets& assets_;
  nvrhi::BindingLayoutHandle layout_;
  nvrhi::ShaderHandle vertex_shader_;
  nvrhi::ShaderHandle pixel_shader_;
  nvrhi::SamplerHandle sampler_;
  nvrhi::GraphicsPipelineHandle pipeline_;
  nvrhi::Format format_ = nvrhi::Format::UNKNOWN;  // That of `pipeline_`.

  nvrhi::BufferHandle vertices_;
  nvrhi::BufferHandle indices_;
  // Those of the last canvas.
  std::unordered_map<const CanvasImage*, Image> images_;
  // By texture. Only for the current canvas.
  std::unordered_map<nvrhi::ITexture*, nvrhi::BindingSetHandle> bindings_;
};

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_CANVAS_PASS_H_
