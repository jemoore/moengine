#include "scene_data.h"

#include <array>
#include <cstddef>

#include "moengine/assets/mesh.h"

namespace moengine {

using nvrhi::Format;

Vec2 FirstSampleOffset(uint32_t samples) {
  return samples == 4 ? Vec2(-0.125f, -0.375f) : Vec2(0);
}

nvrhi::ShaderHandle CreateShader(nvrhi::IDevice* device, nvrhi::ShaderType type,
                                 std::span<const uint32_t> code) {
  return device->createShader(nvrhi::ShaderDesc().setShaderType(type),
                              code.data(), code.size_bytes());
}

nvrhi::InputLayoutHandle CreateVertexLayout(nvrhi::IDevice* device) {
  const auto attribute = [](const char* name, Format format, size_t offset) {
    return nvrhi::VertexAttributeDesc()
        .setName(name)
        .setFormat(format)
        .setOffset(static_cast<uint32_t>(offset))
        .setElementStride(sizeof(Vertex));
  };
  const std::array attributes = {
      attribute("POSITION", Format::RGB32_FLOAT, offsetof(Vertex, position)),
      attribute("NORMAL", Format::RGB32_FLOAT, offsetof(Vertex, normal)),
      attribute("TANGENT", Format::RGBA32_FLOAT, offsetof(Vertex, tangent)),
      attribute("TEXCOORD", Format::RGBA32_FLOAT, offsetof(Vertex, uv)),
      attribute("COLOR", Format::RGBA16_UNORM, offsetof(Vertex, color))};
  return device->createInputLayout(attributes.data(),
                                   static_cast<uint32_t>(attributes.size()));
}

void DrawMeshBatch(nvrhi::ICommandList* commands, nvrhi::GraphicsState& state,
                   const GpuMesh& mesh, const DrawBatch& batch,
                   uint32_t shadow_view) {
  state.vertexBuffers = {nvrhi::VertexBufferBinding().setBuffer(mesh.vertices)};
  state.indexBuffer = nvrhi::IndexBufferBinding()
                          .setBuffer(mesh.indices)
                          .setFormat(Format::R32_UINT);
  commands->setGraphicsState(state);
  const DrawPush push{.first_instance = batch.first_instance,
                      .shadow_view = shadow_view};
  commands->setPushConstants(&push, sizeof(push));
  commands->drawIndexed(nvrhi::DrawArguments()
                            .setVertexCount(batch.index_count)
                            .setInstanceCount(batch.instance_count)
                            .setStartIndexLocation(batch.first_index));
}

}  // namespace moengine
