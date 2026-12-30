// Draws RenderScene::lines, for tools.

#ifndef MOENGINE_RENDERER_SRC_LINE_PASS_H_
#define MOENGINE_RENDERER_SRC_LINE_PASS_H_

#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <span>

#include "moengine/core/math.h"
#include "moengine/renderer/render_scene.h"

namespace moengine {

class LinePass {
 public:
  // `samples` is that of the depth that Draw gets.
  LinePass(nvrhi::IDevice* device, uint32_t samples);

  // False if the driver refused something. Then do not call Draw.
  bool is_usable() const;

  // On top of the finished picture. What is behind `depth` is faint. For
  // `tolerance`, see lines.slang.
  void Draw(nvrhi::ICommandList* commands, std::span<const RenderLine> lines,
            const Mat4& clip_from_world, const Vec2& tolerance,
            nvrhi::ITexture* depth, nvrhi::IFramebuffer* target);

 private:
  void PreparePipeline(const nvrhi::FramebufferInfoEx& info);

  nvrhi::IDevice* const device_;
  const uint32_t depth_slot_;  // In the shader.
  nvrhi::BindingLayoutHandle layout_;
  nvrhi::ShaderHandle vertex_shader_;
  nvrhi::ShaderHandle pixel_shader_;
  nvrhi::GraphicsPipelineHandle pipeline_;
  nvrhi::Format format_ = nvrhi::Format::UNKNOWN;  // That of `pipeline_`.
  nvrhi::BufferHandle lines_;
  nvrhi::BindingSetHandle bindings_;
};

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_LINE_PASS_H_
