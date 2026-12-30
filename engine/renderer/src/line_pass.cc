#include "line_pass.h"

#include <bit>
#include <cstddef>
#include <vector>

#include "scene_data.h"
#include "shaders/lines.h"

namespace moengine {
namespace {

// As in lines.slang.
struct GpuLine {
  Vec4 from;
  Vec4 to;
  Vec4 color;
};
static_assert(sizeof(GpuLine) == 48);

struct LinePush {
  Mat4 clip_from_world;
  Vec2 size;
  Vec2 tolerance;
};
static_assert(sizeof(LinePush) == 80);

}  // namespace

LinePass::LinePass(nvrhi::IDevice* device, uint32_t samples)
    : device_(device), depth_slot_(samples > 1 ? 2 : 1) {
  using Item = nvrhi::BindingLayoutItem;
  layout_ = device_->createBindingLayout(
      nvrhi::BindingLayoutDesc()
          .setVisibility(nvrhi::ShaderType::AllGraphics)
          .addItem(Item::PushConstants(0, sizeof(LinePush)))
          .addItem(Item::StructuredBuffer_SRV(0))
          .addItem(Item::Texture_SRV(depth_slot_)));
  vertex_shader_ =
      CreateShader(device_, nvrhi::ShaderType::Vertex, shaders::kLineVs);
  pixel_shader_ = samples > 1 ? CreateShader(device_, nvrhi::ShaderType::Pixel,
                                             shaders::kLineMultisampledPs)
                              : CreateShader(device_, nvrhi::ShaderType::Pixel,
                                             shaders::kLinePs);
}

bool LinePass::is_usable() const {
  return layout_ && vertex_shader_ && pixel_shader_;
}

void LinePass::PreparePipeline(const nvrhi::FramebufferInfoEx& info) {
  if (pipeline_ && format_ == info.colorFormats[0]) return;
  format_ = info.colorFormats[0];
  nvrhi::GraphicsPipelineDesc desc;
  desc.VS = vertex_shader_;
  desc.PS = pixel_shader_;
  desc.bindingLayouts = {layout_};
  desc.renderState.rasterState.setCullNone();
  desc.renderState.depthStencilState.setDepthTestEnable(false)
      .setDepthWriteEnable(false);
  desc.renderState.blendState.targets[0]
      .setBlendEnable(true)
      .setSrcBlend(nvrhi::BlendFactor::SrcAlpha)
      .setDestBlend(nvrhi::BlendFactor::InvSrcAlpha)
      .setSrcBlendAlpha(nvrhi::BlendFactor::Zero)
      .setDestBlendAlpha(nvrhi::BlendFactor::One);
  pipeline_ = device_->createGraphicsPipeline(desc, info);
}

void LinePass::Draw(nvrhi::ICommandList* commands,
                    std::span<const RenderLine> lines,
                    const Mat4& clip_from_world, const Vec2& tolerance,
                    nvrhi::ITexture* depth, nvrhi::IFramebuffer* target) {
  std::vector<GpuLine> data;
  data.reserve(lines.size());
  for (const RenderLine& line : lines) {
    data.push_back({.from = Vec4(line.from, 1),
                    .to = Vec4(line.to, 1),
                    .color = Vec4(line.color.r, line.color.g, line.color.b,
                                  line.color.a)});
  }
  if (data.empty()) return;
  const nvrhi::FramebufferInfoEx& info = target->getFramebufferInfo();
  PreparePipeline(info);
  const size_t size = data.size() * sizeof(GpuLine);
  if (!lines_ || lines_->getDesc().byteSize < size) {
    lines_ =
        device_->createBuffer(nvrhi::BufferDesc()
                                  .setByteSize(std::bit_ceil(size))
                                  .setStructStride(sizeof(GpuLine))
                                  .setDebugName("Lines")
                                  .enableAutomaticStateTracking(
                                      nvrhi::ResourceStates::ShaderResource));
  }
  commands->writeBuffer(lines_, data.data(), size);
  using Item = nvrhi::BindingSetItem;
  bindings_ = device_->createBindingSet(
      nvrhi::BindingSetDesc()
          .addItem(Item::PushConstants(0, sizeof(LinePush)))
          .addItem(Item::StructuredBuffer_SRV(0, lines_))
          .addItem(Item::Texture_SRV(depth_slot_, depth)),
      layout_);
  nvrhi::GraphicsState state;
  state.pipeline = pipeline_;
  state.framebuffer = target;
  state.bindings = {bindings_};
  state.viewport.addViewportAndScissorRect(info.getViewport());
  commands->setGraphicsState(state);
  const LinePush push = {.clip_from_world = clip_from_world,
                         .size = Vec2(info.width, info.height),
                         .tolerance = tolerance};
  commands->setPushConstants(&push, sizeof(push));
  commands->draw(nvrhi::DrawArguments().setVertexCount(
      static_cast<uint32_t>(6 * data.size())));
}

}  // namespace moengine
