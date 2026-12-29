#include "overlay_pass.h"

#include <array>
#include <bit>
#include <cstdint>
#include <vector>

#include "scene_data.h"
#include "shaders/overlay.h"

namespace moengine {
namespace {

// As in overlay.slang.
struct GpuQuad {
  Vec4 rect;
  Vec4 uv;
  Vec4 color;
  uint32_t is_glyph;
  std::array<uint32_t, 3> unused;
};
static_assert(sizeof(GpuQuad) == 64);

struct OverlayPush {
  Vec2 size;
  uint32_t first;
  uint32_t unused;
};
static_assert(sizeof(OverlayPush) == 16);

// Quads that are drawn with the same texture, one after the other.
struct Batch {
  nvrhi::ITexture* image = nullptr;
  uint32_t first = 0;
  uint32_t count = 0;
};

}  // namespace

OverlayPass::OverlayPass(nvrhi::IDevice* device, GpuAssets& assets)
    : device_(device), assets_(assets) {
  using Item = nvrhi::BindingLayoutItem;
  layout_ = device_->createBindingLayout(
      nvrhi::BindingLayoutDesc()
          .setVisibility(nvrhi::ShaderType::AllGraphics)
          .addItem(Item::PushConstants(0, sizeof(OverlayPush)))
          .addItem(Item::StructuredBuffer_SRV(0))
          .addItem(Item::Texture_SRV(1))
          .addItem(Item::Texture_SRV(2))
          .addItem(Item::Sampler(0)));
  vertex_shader_ =
      CreateShader(device_, nvrhi::ShaderType::Vertex, shaders::kOverlayVs);
  pixel_shader_ =
      CreateShader(device_, nvrhi::ShaderType::Pixel, shaders::kOverlayPs);
  sampler_ = device_->createSampler(
      nvrhi::SamplerDesc().setAllFilters(true).setAllAddressModes(
          nvrhi::SamplerAddressMode::Clamp));
}

bool OverlayPass::is_usable() const {
  return layout_ && vertex_shader_ && pixel_shader_ && sampler_;
}

void OverlayPass::PreparePipeline(const nvrhi::FramebufferInfoEx& info) {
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

void OverlayPass::UploadAtlas(
    nvrhi::ICommandList* commands,
    const std::shared_ptr<const OverlayAtlas>& atlas) {
  if (atlas_ && atlas == uploaded_atlas_) return;
  const uint32_t width = atlas ? atlas->width : 1;
  const uint32_t height = atlas ? atlas->height : 1;
  if (!atlas_ || atlas_->getDesc().width != width ||
      atlas_->getDesc().height != height) {
    atlas_ =
        device_->createTexture(nvrhi::TextureDesc()
                                   .setWidth(width)
                                   .setHeight(height)
                                   .setFormat(nvrhi::Format::R8_UNORM)
                                   .setDebugName("Glyphs")
                                   .enableAutomaticStateTracking(
                                       nvrhi::ResourceStates::ShaderResource));
  }
  constexpr uint8_t kNothing = 0;
  commands->writeTexture(atlas_, 0, 0, atlas ? atlas->pixels.data() : &kNothing,
                         width);
  uploaded_atlas_ = atlas;
}

nvrhi::IBindingSet* OverlayPass::FindBindings(nvrhi::ITexture* image) {
  nvrhi::BindingSetHandle& bindings = bindings_[image];
  if (!bindings) {
    using Item = nvrhi::BindingSetItem;
    bindings = device_->createBindingSet(
        nvrhi::BindingSetDesc()
            .addItem(Item::PushConstants(0, sizeof(OverlayPush)))
            .addItem(Item::StructuredBuffer_SRV(0, quads_))
            .addItem(Item::Texture_SRV(1, atlas_))
            .addItem(Item::Texture_SRV(2, image))
            .addItem(Item::Sampler(0, sampler_)),
        layout_);
  }
  return bindings;
}

void OverlayPass::Draw(nvrhi::ICommandList* commands,
                       const RenderOverlay& overlay,
                       nvrhi::IFramebuffer* target) {
  // Not true for numbers that are not finite either.
  if (!(overlay.size.x > 0 && overlay.size.y > 0)) return;
  std::vector<GpuQuad> quads;
  std::vector<Batch> batches;
  quads.reserve(overlay.quads.size());
  for (const OverlayQuad& quad : overlay.quads) {
    if (quad.is_glyph && !overlay.atlas) continue;
    // Glyphs do not use the image, so they fit into any batch.
    nvrhi::ITexture* image =
        quad.is_glyph && !batches.empty()
            ? batches.back().image
            : assets_.FindTexture(quad.is_glyph ? AssetId() : quad.texture);
    if (!image) continue;  // Still loading.
    if (batches.empty() || batches.back().image != image) {
      batches.push_back(
          {.image = image, .first = static_cast<uint32_t>(quads.size())});
    }
    ++batches.back().count;
    quads.push_back(
        {.rect = Vec4(quad.min, quad.max),
         .uv = Vec4(quad.uv_min, quad.uv_max),
         .color = Vec4(quad.color.r, quad.color.g, quad.color.b, quad.color.a),
         .is_glyph = quad.is_glyph ? 1u : 0u,
         .unused = {}});
  }
  if (quads.empty()) return;

  const nvrhi::FramebufferInfoEx& info = target->getFramebufferInfo();
  PreparePipeline(info);
  // Holds on to textures that may have been replaced, so begin again.
  bindings_.clear();
  UploadAtlas(commands, overlay.atlas);
  const size_t size = quads.size() * sizeof(GpuQuad);
  if (!quads_ || quads_->getDesc().byteSize < size) {
    quads_ =
        device_->createBuffer(nvrhi::BufferDesc()
                                  .setByteSize(std::bit_ceil(size))
                                  .setStructStride(sizeof(GpuQuad))
                                  .setDebugName("Overlay quads")
                                  .enableAutomaticStateTracking(
                                      nvrhi::ResourceStates::ShaderResource));
  }
  commands->writeBuffer(quads_, quads.data(), size);

  for (const Batch& batch : batches) {
    nvrhi::GraphicsState state;
    state.pipeline = pipeline_;
    state.framebuffer = target;
    state.bindings = {FindBindings(batch.image)};
    state.viewport.addViewportAndScissorRect(info.getViewport());
    commands->setGraphicsState(state);
    const OverlayPush push = {
        .size = overlay.size, .first = batch.first, .unused = 0};
    commands->setPushConstants(&push, sizeof(push));
    commands->draw(nvrhi::DrawArguments().setVertexCount(6 * batch.count));
  }
}

}  // namespace moengine
