#include "brdf_table.h"

#include "shaders/brdf_table.h"

namespace moengine {

nvrhi::TextureHandle CreateBrdfTable(nvrhi::IDevice* device,
                                     nvrhi::ICommandList* commands) {
  const nvrhi::TextureHandle table = device->createTexture(
      nvrhi::TextureDesc()
          .setWidth(kBrdfTableSize)
          .setHeight(kBrdfTableSize)
          .setFormat(nvrhi::Format::RG16_FLOAT)
          .setIsUAV(true)
          .setDebugName("BRDF table")
          .enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource));
  const nvrhi::BindingLayoutHandle layout = device->createBindingLayout(
      nvrhi::BindingLayoutDesc()
          .setVisibility(nvrhi::ShaderType::Compute)
          .addItem(nvrhi::BindingLayoutItem::Texture_UAV(0)));
  const nvrhi::BindingSetHandle bindings = device->createBindingSet(
      nvrhi::BindingSetDesc().addItem(
          nvrhi::BindingSetItem::Texture_UAV(0, table)),
      layout);
  const nvrhi::ShaderHandle shader = device->createShader(
      nvrhi::ShaderDesc().setShaderType(nvrhi::ShaderType::Compute),
      shaders::kBrdfTableCs.data(), shaders::kBrdfTableCs.size_bytes());
  const nvrhi::ComputePipelineHandle pipeline = device->createComputePipeline(
      nvrhi::ComputePipelineDesc().setComputeShader(shader).addBindingLayout(
          layout));
  commands->setComputeState(
      nvrhi::ComputeState().setPipeline(pipeline).addBindingSet(bindings));
  commands->dispatch((kBrdfTableSize + 7) / 8, (kBrdfTableSize + 7) / 8);
  return table;
}

}  // namespace moengine
