#include "shadow_pass.h"

#include "shaders/shadow_map.h"

namespace moengine {

ShadowPass::ShadowPass(nvrhi::IDevice* device, GpuAssets& assets)
    : device_(device), assets_(assets) {
  using Item = nvrhi::BindingLayoutItem;
  layout_ = device_->createBindingLayout(
      nvrhi::BindingLayoutDesc()
          .setVisibility(nvrhi::ShaderType::AllGraphics)
          .setRegisterSpaceAndDescriptorSet(0)
          .addItem(Item::PushConstants(0, sizeof(DrawPush)))
          .addItem(Item::StructuredBuffer_SRV(0))
          .addItem(Item::StructuredBuffer_SRV(1))
          .addItem(Item::StructuredBuffer_SRV(8))
          .addItem(Item::StructuredBuffer_SRV(12)));

  nvrhi::FramebufferInfo target;
  target.setDepthFormat(nvrhi::Format::D32);
  nvrhi::GraphicsPipelineDesc desc;
  desc.inputLayout = CreateVertexLayout(device_);
  // Both sides, so that a wall seen from behind keeps the light out.
  desc.renderState.rasterState.setCullNone();
  desc.renderState.depthStencilState.setDepthFunc(
      nvrhi::ComparisonFunc::Greater);  // Reversed depth.
  desc.bindingLayouts = {layout_};
  desc.VS =
      CreateShader(device_, nvrhi::ShaderType::Vertex, shaders::kShadowVs);
  opaque_pipeline_ = device_->createGraphicsPipeline(desc, target);

  desc.bindingLayouts = {layout_, assets_.material_layout()};
  desc.VS = CreateShader(device_, nvrhi::ShaderType::Vertex,
                         shaders::kShadowMaskedVs);
  desc.PS =
      CreateShader(device_, nvrhi::ShaderType::Pixel, shaders::kShadowMaskedPs);
  masked_pipeline_ = device_->createGraphicsPipeline(desc, target);
}

bool ShadowPass::is_usable() const {
  return opaque_pipeline_ && masked_pipeline_;
}

void ShadowPass::CreateCascades(uint32_t size) {
  cascades_ = device_->createTexture(
      nvrhi::TextureDesc()
          .setDimension(nvrhi::TextureDimension::Texture2DArray)
          .setWidth(size)
          .setHeight(size)
          .setArraySize(kShadowCascades)
          .setFormat(nvrhi::Format::D32)
          .setIsRenderTarget(true)
          .setDebugName("Shadow cascades")
          .enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource));
  for (uint32_t i = 0; i < kShadowCascades; ++i) {
    cascade_framebuffers_[i] =
        device_->createFramebuffer(nvrhi::FramebufferDesc().setDepthAttachment(
            cascades_, nvrhi::TextureSubresourceSet(0, 1, i, 1)));
  }
}

void ShadowPass::CreateAtlas(uint32_t size) {
  atlas_ = device_->createTexture(
      nvrhi::TextureDesc()
          .setWidth(size)
          .setHeight(size)
          .setFormat(nvrhi::Format::D32)
          .setIsRenderTarget(true)
          .setDebugName("Shadow atlas")
          .enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource));
  atlas_framebuffer_ = device_->createFramebuffer(
      nvrhi::FramebufferDesc().setDepthAttachment(atlas_));
}

ShadowPass::Maps ShadowPass::PrepareMaps(nvrhi::ICommandList* commands,
                                         bool needs_cascades,
                                         bool needs_atlas) {
  // Shaders must not see a texture that has never been written. The large ones
  // are cleared before drawing.
  const auto clear = [&](nvrhi::ITexture* map) {
    commands->clearDepthStencilTexture(map, nvrhi::AllSubresources, true, 0,
                                       false, 0);
  };
  if (needs_cascades && (!cascades_ || cascades_->getDesc().width == 1)) {
    CreateCascades(kShadowMapSize);
  } else if (!cascades_) {
    CreateCascades(1);
    clear(cascades_);
  }
  if (needs_atlas && (!atlas_ || atlas_->getDesc().width == 1)) {
    CreateAtlas(kShadowAtlasSize);
  } else if (!atlas_) {
    CreateAtlas(1);
    clear(atlas_);
  }
  return {.cascades = cascades_, .atlas = atlas_};
}

void ShadowPass::UpdateBindings(const SceneBuffers& buffers) {
  if (bindings_ && bound_ == buffers) return;
  bound_ = buffers;
  using Item = nvrhi::BindingSetItem;
  bindings_ = device_->createBindingSet(
      nvrhi::BindingSetDesc()
          .addItem(Item::PushConstants(0, sizeof(DrawPush)))
          .addItem(Item::StructuredBuffer_SRV(0, buffers.instances))
          .addItem(Item::StructuredBuffer_SRV(1, buffers.instance_ids))
          .addItem(Item::StructuredBuffer_SRV(8, buffers.shadow_views))
          .addItem(Item::StructuredBuffer_SRV(12, buffers.material_overrides)),
      layout_);
}

void ShadowPass::DrawView(nvrhi::ICommandList* commands,
                          nvrhi::GraphicsState& state, const DrawList& list,
                          uint32_t shadow_view) {
  for (const DrawBatch& batch : list.opaque) {
    if (batch.alpha_mode == AlphaMode::kMask) {
      state.pipeline = masked_pipeline_;
      state.bindings = {bindings_, assets_.material(batch.material).bindings};
    } else {
      state.pipeline = opaque_pipeline_;
      state.bindings = {bindings_};
    }
    DrawMeshBatch(commands, state, assets_.mesh(batch.mesh), batch,
                  shadow_view);
  }
}

void ShadowPass::DrawCascades(
    nvrhi::ICommandList* commands, const SceneBuffers& buffers,
    std::span<const DrawList, kShadowCascades> lists) {
  UpdateBindings(buffers);
  commands->clearDepthStencilTexture(cascades_, nvrhi::AllSubresources, true, 0,
                                     false, 0);
  for (uint32_t i = 0; i < kShadowCascades; ++i) {
    nvrhi::GraphicsState state;
    state.framebuffer = cascade_framebuffers_[i];
    state.viewport.addViewportAndScissorRect(
        cascade_framebuffers_[i]->getFramebufferInfo().getViewport());
    DrawView(commands, state, lists[i], i);
  }
}

void ShadowPass::DrawAtlas(nvrhi::ICommandList* commands,
                           const SceneBuffers& buffers,
                           std::span<const LocalShadowView> views,
                           std::span<const DrawList> lists) {
  UpdateBindings(buffers);
  commands->clearDepthStencilTexture(atlas_, nvrhi::AllSubresources, true, 0,
                                     false, 0);
  for (uint32_t i = 0; i < views.size(); ++i) {
    const auto left = static_cast<float>(views[i].x);
    const auto top = static_cast<float>(views[i].y);
    const auto size = static_cast<float>(views[i].size);
    nvrhi::GraphicsState state;
    state.framebuffer = atlas_framebuffer_;
    state.viewport.addViewportAndScissorRect(
        nvrhi::Viewport(left, left + size, top, top + size, 0, 1));
    DrawView(commands, state, lists[i],
             static_cast<uint32_t>(kShadowCascades) + i);
  }
}

}  // namespace moengine
