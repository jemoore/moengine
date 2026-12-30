#include "canvas_pass.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>

#include "moengine/core/check.h"
#include "scene_data.h"
#include "shaders/canvas.h"

namespace moengine {
namespace {

// Of `canvas`, in pixels of the target. Nothing if it is empty.
std::optional<nvrhi::Rect> ClipRect(const CanvasDraw& draw,
                                    const Canvas& canvas,
                                    const nvrhi::Viewport& target) {
  const Vec2 scale = Vec2(target.width(), target.height()) / canvas.size;
  // Written so that numbers that are not finite end up at an edge.
  const auto place = [](float value, float limit) {
    return static_cast<int>(
        std::lround(std::fmax(0.f, std::fmin(value, limit))));
  };
  const nvrhi::Rect rect(place(draw.clip_min.x * scale.x, target.width()),
                         place(draw.clip_max.x * scale.x, target.width()),
                         place(draw.clip_min.y * scale.y, target.height()),
                         place(draw.clip_max.y * scale.y, target.height()));
  if (rect.minX >= rect.maxX || rect.minY >= rect.maxY) return std::nullopt;
  return rect;
}

bool AreIndicesValid(const Canvas& canvas) {
  return std::ranges::all_of(
             canvas.indices,
             [&](uint32_t index) { return index < canvas.vertices.size(); }) &&
         std::ranges::all_of(canvas.draws, [&](const CanvasDraw& draw) {
           return draw.first_index <= canvas.indices.size() &&
                  draw.index_count <= canvas.indices.size() - draw.first_index;
         });
}

}  // namespace

CanvasPass::CanvasPass(nvrhi::IDevice* device, GpuAssets& assets)
    : device_(device), assets_(assets) {
  using Item = nvrhi::BindingLayoutItem;
  layout_ = device_->createBindingLayout(
      nvrhi::BindingLayoutDesc()
          .setVisibility(nvrhi::ShaderType::AllGraphics)
          .addItem(Item::PushConstants(0, sizeof(Vec2)))
          .addItem(Item::RawBuffer_SRV(0))
          .addItem(Item::Texture_SRV(1))
          .addItem(Item::Sampler(0)));
  vertex_shader_ =
      CreateShader(device_, nvrhi::ShaderType::Vertex, shaders::kCanvasVs);
  pixel_shader_ =
      CreateShader(device_, nvrhi::ShaderType::Pixel, shaders::kCanvasPs);
  sampler_ = device_->createSampler(
      nvrhi::SamplerDesc().setAllFilters(true).setAllAddressModes(
          nvrhi::SamplerAddressMode::Clamp));
}

bool CanvasPass::is_usable() const {
  return layout_ && vertex_shader_ && pixel_shader_ && sampler_;
}

void CanvasPass::PreparePipeline(const nvrhi::FramebufferInfoEx& info) {
  if (pipeline_ && format_ == info.colorFormats[0]) return;
  format_ = info.colorFormats[0];
  nvrhi::GraphicsPipelineDesc desc;
  desc.VS = vertex_shader_;
  desc.PS = pixel_shader_;
  desc.bindingLayouts = {layout_};
  desc.renderState.rasterState.setCullNone().enableScissor();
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

void CanvasPass::UploadBuffers(nvrhi::ICommandList* commands,
                               const Canvas& canvas) {
  const size_t vertex_bytes = canvas.vertices.size() * sizeof(CanvasVertex);
  if (!vertices_ || vertices_->getDesc().byteSize < vertex_bytes) {
    vertices_ =
        device_->createBuffer(nvrhi::BufferDesc()
                                  .setByteSize(std::bit_ceil(vertex_bytes))
                                  .setCanHaveRawViews(true)
                                  .setDebugName("Canvas vertices")
                                  .enableAutomaticStateTracking(
                                      nvrhi::ResourceStates::ShaderResource));
  }
  const size_t index_bytes = canvas.indices.size() * sizeof(uint32_t);
  if (!indices_ || indices_->getDesc().byteSize < index_bytes) {
    indices_ = device_->createBuffer(
        nvrhi::BufferDesc()
            .setByteSize(std::bit_ceil(index_bytes))
            .setIsIndexBuffer(true)
            .setDebugName("Canvas indices")
            .enableAutomaticStateTracking(nvrhi::ResourceStates::IndexBuffer));
  }
  commands->writeBuffer(vertices_, canvas.vertices.data(), vertex_bytes);
  commands->writeBuffer(indices_, canvas.indices.data(), index_bytes);
}

void CanvasPass::UploadImages(nvrhi::ICommandList* commands,
                              const Canvas& canvas) {
  for (auto& [address, image] : images_) image.is_used = false;
  for (const CanvasDraw& draw : canvas.draws) {
    const auto* const source =
        std::get_if<std::shared_ptr<const CanvasImage>>(&draw.source);
    if (!source || !*source) continue;
    const CanvasImage& pixels = **source;
    if (pixels.width == 0 || pixels.height == 0 ||
        pixels.width > kMaxRenderSize || pixels.height > kMaxRenderSize ||
        pixels.pixels.size() != size_t{pixels.width} * pixels.height) {
      continue;
    }
    Image& image = images_[source->get()];
    image.is_used = true;
    if (image.texture) continue;
    image.source = *source;
    image.texture =
        device_->createTexture(nvrhi::TextureDesc()
                                   .setWidth(pixels.width)
                                   .setHeight(pixels.height)
                                   .setFormat(nvrhi::Format::SRGBA8_UNORM)
                                   .setDebugName("Canvas image")
                                   .enableAutomaticStateTracking(
                                       nvrhi::ResourceStates::ShaderResource));
    if (!image.texture) continue;
    commands->writeTexture(image.texture, 0, 0, pixels.pixels.data(),
                           size_t{pixels.width} * sizeof(uint32_t));
  }
  // The GPU may still use them. NVRHI keeps them until it does not.
  std::erase_if(images_, [](const auto& item) { return !item.second.is_used; });
}

nvrhi::ITexture* CanvasPass::FindTexture(
    const CanvasSource& source, std::span<const nvrhi::TextureHandle> views) {
  if (const auto* const image =
          std::get_if<std::shared_ptr<const CanvasImage>>(&source)) {
    const auto it = images_.find(image->get());
    return it == images_.end() ? nullptr : it->second.texture.Get();
  }
  if (const auto* const view = std::get_if<CanvasViewIndex>(&source)) {
    return view->index < views.size() ? views[view->index].Get() : nullptr;
  }
  const auto* const asset = std::get_if<AssetId>(&source);
  return assets_.FindTexture(asset ? *asset : AssetId());
}

nvrhi::IBindingSet* CanvasPass::FindBindings(nvrhi::ITexture* texture) {
  nvrhi::BindingSetHandle& bindings = bindings_[texture];
  if (!bindings) {
    using Item = nvrhi::BindingSetItem;
    bindings = device_->createBindingSet(
        nvrhi::BindingSetDesc()
            .addItem(Item::PushConstants(0, sizeof(Vec2)))
            .addItem(Item::RawBuffer_SRV(0, vertices_))
            .addItem(Item::Texture_SRV(1, texture))
            .addItem(Item::Sampler(0, sampler_)),
        layout_);
  }
  return bindings;
}

void CanvasPass::Draw(nvrhi::ICommandList* commands, const Canvas& canvas,
                      std::span<const nvrhi::TextureHandle> views,
                      nvrhi::IFramebuffer* target) {
  const nvrhi::FramebufferInfoEx& info = target->getFramebufferInfo();
  commands->clearTextureFloat(target->getDesc().colorAttachments[0].texture,
                              nvrhi::AllSubresources, nvrhi::Color(0, 0, 0, 1));
  // Not true for numbers that are not finite either.
  if (!(canvas.size.x > 0 && canvas.size.y > 0) || canvas.vertices.empty() ||
      canvas.indices.empty()) {
    return;
  }
  MO_CHECK(AreIndicesValid(canvas), "a canvas refers to missing vertices");
  PreparePipeline(info);
  bindings_.clear();
  UploadBuffers(commands, canvas);
  UploadImages(commands, canvas);

  const nvrhi::Viewport viewport = info.getViewport();
  for (const CanvasDraw& draw : canvas.draws) {
    const std::optional<nvrhi::Rect> clip = ClipRect(draw, canvas, viewport);
    nvrhi::ITexture* const texture = FindTexture(draw.source, views);
    if (!clip || !texture || draw.index_count == 0) continue;
    nvrhi::GraphicsState state;
    state.pipeline = pipeline_;
    state.framebuffer = target;
    state.bindings = {FindBindings(texture)};
    state.indexBuffer = {
        .buffer = indices_, .format = nvrhi::Format::R32_UINT, .offset = 0};
    state.viewport.addViewport(viewport).addScissorRect(*clip);
    commands->setGraphicsState(state);
    commands->setPushConstants(&canvas.size, sizeof(canvas.size));
    commands->drawIndexed(nvrhi::DrawArguments()
                              .setVertexCount(draw.index_count)
                              .setStartIndexLocation(draw.first_index));
  }
}

}  // namespace moengine
