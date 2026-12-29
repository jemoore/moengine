#include "shadow_pass.h"

#include "shaders/shadow_map.h"

namespace moengine {

ShadowPass::ShadowPass(nvrhi::IDevice* device, GpuAssets& assets)
    : device_(device), assets_(assets) {
  using Item = nvrhi::BindingLayoutItem;
  layout_ = device_->createBindingLayout(
      nvrhi::BindingLayoutDesc()
          .setVisibility(nvrhi::ShaderType::Vertex)
          .setRegisterSpaceAndDescriptorSet(0)
          .addItem(Item::PushConstants(0, sizeof(DrawPush)))
          .addItem(Item::ConstantBuffer(1))
          .addItem(Item::StructuredBuffer_SRV(0))
          .addItem(Item::StructuredBuffer_SRV(1)));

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

void ShadowPass::CreateMap(uint32_t size) {
  map_ = device_->createTexture(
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
    framebuffers_[i] =
        device_->createFramebuffer(nvrhi::FramebufferDesc().setDepthAttachment(
            map_, nvrhi::TextureSubresourceSet(0, 1, i, 1)));
  }
}

nvrhi::ITexture* ShadowPass::PrepareMap(nvrhi::ICommandList* commands,
                                        bool needed) {
  const uint32_t size = needed ? kShadowMapSize : 1;
  if (!map_ || map_->getDesc().width < size) {
    CreateMap(size);
    // Shaders must not see a texture that has never been written.
    if (!needed) {
      commands->clearDepthStencilTexture(map_, nvrhi::AllSubresources, true, 0,
                                         false, 0);
    }
  }
  return map_;
}

void ShadowPass::Draw(nvrhi::ICommandList* commands,
                      const SceneBuffers& buffers,
                      std::span<const DrawList, kShadowCascades> lists) {
  if (!bindings_ || bound_ != buffers) {
    bound_ = buffers;
    using Item = nvrhi::BindingSetItem;
    bindings_ = device_->createBindingSet(
        nvrhi::BindingSetDesc()
            .addItem(Item::PushConstants(0, sizeof(DrawPush)))
            .addItem(Item::ConstantBuffer(1, buffers.frame))
            .addItem(Item::StructuredBuffer_SRV(0, buffers.instances))
            .addItem(Item::StructuredBuffer_SRV(1, buffers.instance_ids)),
        layout_);
  }
  commands->beginMarker("Shadows");
  commands->clearDepthStencilTexture(map_, nvrhi::AllSubresources, true, 0,
                                     false, 0);
  for (uint32_t i = 0; i < kShadowCascades; ++i) {
    nvrhi::GraphicsState state;
    state.framebuffer = framebuffers_[i];
    state.viewport.addViewportAndScissorRect(
        framebuffers_[i]->getFramebufferInfo().getViewport());
    for (const DrawBatch& batch : lists[i].opaque) {
      if (batch.alpha_mode == AlphaMode::kMask) {
        state.pipeline = masked_pipeline_;
        state.bindings = {bindings_, assets_.material(batch.material).bindings};
      } else {
        state.pipeline = opaque_pipeline_;
        state.bindings = {bindings_};
      }
      DrawMeshBatch(commands, state, assets_.mesh(batch.mesh), batch, i);
    }
  }
  commands->endMarker();
}

}  // namespace moengine
