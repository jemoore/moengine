#include "cube_scene.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "moengine/core/math.h"
#include "shaders/cube.h"

namespace moengine {
namespace {

using nvrhi::Format;
using nvrhi::ResourceStates;

constexpr uint32_t kTextureSize = 256;
constexpr uint32_t kTextureMips = 9;
constexpr uint32_t kSamples = 4;
constexpr uint32_t kVertexCount = 36;

struct CubeVertex {
  Vec3 position;
  Vec3 normal;
  Vec2 uv;
};

struct CubePush {
  Mat4 clip_from_world;
  Mat4 world_from_object;
};
static_assert(sizeof(CubePush) == 128);  // The most Vulkan guarantees.

std::vector<CubeVertex> CubeVertices() {
  // Two counterclockwise triangles, seen from outside. V points down.
  constexpr std::array<Vec2, 6> kCorners = {Vec2(-1, -1), Vec2(1, -1),
                                            Vec2(1, 1),   Vec2(-1, -1),
                                            Vec2(1, 1),   Vec2(-1, 1)};
  const std::array<Vec3, 6> normals = {Vec3(1, 0, 0), Vec3(-1, 0, 0),
                                       Vec3(0, 1, 0), Vec3(0, -1, 0),
                                       Vec3(0, 0, 1), Vec3(0, 0, -1)};
  std::vector<CubeVertex> vertices;
  for (const Vec3& normal : normals) {
    const Vec3 up = normal.y == 0.0f ? kWorldUp : Vec3(0, 0, -normal.y);
    const Vec3 right = glm::cross(up, normal);
    for (const Vec2& corner : kCorners) {
      vertices.push_back(
          {.position = (normal + right * corner.x + up * corner.y) * 0.5f,
           .normal = normal,
           .uv = Vec2(corner.x + 1, 1 - corner.y) * 0.5f});
    }
  }
  return vertices;
}

nvrhi::ShaderHandle Shader(nvrhi::IDevice* device, nvrhi::ShaderType type,
                           std::span<const uint32_t> code) {
  return device->createShader(nvrhi::ShaderDesc().setShaderType(type),
                              code.data(), code.size_bytes());
}

}  // namespace

CubeScene::CubeScene(nvrhi::IDevice* device) : device_(device) {
  const std::vector<CubeVertex> vertices = CubeVertices();
  vertices_ = device_->createBuffer(
      nvrhi::BufferDesc()
          .setByteSize(vertices.size() * sizeof(CubeVertex))
          .setIsVertexBuffer(true)
          .setDebugName("Cube vertices")
          .enableAutomaticStateTracking(ResourceStates::VertexBuffer));
  const nvrhi::CommandListHandle commands = device_->createCommandList();
  commands->open();
  commands->writeBuffer(vertices_, vertices.data(),
                        vertices.size() * sizeof(CubeVertex));
  commands->close();
  device_->executeCommandList(commands);

  CreateTexture();

  layout_ = device_->createBindingLayout(
      nvrhi::BindingLayoutDesc()
          .setVisibility(nvrhi::ShaderType::AllGraphics)
          .addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(CubePush)))
          .addItem(nvrhi::BindingLayoutItem::Texture_SRV(0))
          .addItem(nvrhi::BindingLayoutItem::Sampler(0)));
  bindings_ = device_->createBindingSet(
      nvrhi::BindingSetDesc()
          .addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(CubePush)))
          .addItem(nvrhi::BindingSetItem::Texture_SRV(0, texture_))
          .addItem(nvrhi::BindingSetItem::Sampler(
              0, device_->createSampler(
                     nvrhi::SamplerDesc().setAllFilters(true).setMaxAnisotropy(
                         8)))),
      layout_);
}

void CubeScene::CreateTexture() {
  texture_ = device_->createTexture(
      nvrhi::TextureDesc()
          .setWidth(kTextureSize)
          .setHeight(kTextureSize)
          .setMipLevels(kTextureMips)
          .setFormat(Format::RGBA8_UNORM)
          .setIsUAV(true)
          .setDebugName("Cube texture")
          .enableAutomaticStateTracking(ResourceStates::ShaderResource));
  const nvrhi::BindingLayoutHandle layout = device_->createBindingLayout(
      nvrhi::BindingLayoutDesc()
          .setVisibility(nvrhi::ShaderType::Compute)
          .addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(uint32_t)))
          .addItem(nvrhi::BindingLayoutItem::Texture_UAV(0)));
  const nvrhi::ComputePipelineHandle pipeline = device_->createComputePipeline(
      nvrhi::ComputePipelineDesc()
          .setComputeShader(
              Shader(device_, nvrhi::ShaderType::Compute, shaders::kTextureCs))
          .addBindingLayout(layout));
  const nvrhi::CommandListHandle commands = device_->createCommandList();
  commands->open();
  for (uint32_t mip = 0; mip < kTextureMips; ++mip) {
    const nvrhi::BindingSetHandle bindings = device_->createBindingSet(
        nvrhi::BindingSetDesc()
            .addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(uint32_t)))
            .addItem(nvrhi::BindingSetItem::Texture_UAV(
                0, texture_, Format::UNKNOWN,
                nvrhi::TextureSubresourceSet(mip, 1, 0, 1))),
        layout);
    commands->setComputeState(
        nvrhi::ComputeState().setPipeline(pipeline).addBindingSet(bindings));
    const uint32_t size = kTextureSize >> mip;
    commands->setPushConstants(&size, sizeof(size));
    commands->dispatch((size + 7) / 8, (size + 7) / 8);
  }
  commands->close();
  device_->executeCommandList(commands);
}

void CubeScene::PrepareTarget(const nvrhi::FramebufferInfoEx& info) {
  if (color_ && color_->getDesc().width == info.width &&
      color_->getDesc().height == info.height &&
      color_->getDesc().format == info.colorFormats[0]) {
    return;
  }
  const auto desc = nvrhi::TextureDesc()
                        .setWidth(info.width)
                        .setHeight(info.height)
                        .setSampleCount(kSamples)
                        .setDimension(nvrhi::TextureDimension::Texture2DMS)
                        .setIsRenderTarget(true)
                        .setKeepInitialState(true);
  color_ =
      device_->createTexture(nvrhi::TextureDesc(desc)
                                 .setFormat(info.colorFormats[0])
                                 .setInitialState(ResourceStates::RenderTarget)
                                 .setDebugName("Cube color"));
  depth_ =
      device_->createTexture(nvrhi::TextureDesc(desc)
                                 .setFormat(Format::D32)
                                 .setInitialState(ResourceStates::DepthWrite)
                                 .setDebugName("Cube depth"));
  framebuffer_ = device_->createFramebuffer(
      nvrhi::FramebufferDesc().addColorAttachment(color_).setDepthAttachment(
          depth_));

  const auto attribute = [](const char* name, Format format, size_t offset) {
    return nvrhi::VertexAttributeDesc()
        .setName(name)
        .setFormat(format)
        .setOffset(static_cast<uint32_t>(offset))
        .setElementStride(sizeof(CubeVertex));
  };
  const std::array attributes = {
      attribute("POSITION", Format::RGB32_FLOAT,
                offsetof(CubeVertex, position)),
      attribute("NORMAL", Format::RGB32_FLOAT, offsetof(CubeVertex, normal)),
      attribute("TEXCOORD", Format::RG32_FLOAT, offsetof(CubeVertex, uv))};
  nvrhi::GraphicsPipelineDesc pipeline;
  pipeline.inputLayout = device_->createInputLayout(
      attributes.data(), static_cast<uint32_t>(attributes.size()));
  pipeline.VS = Shader(device_, nvrhi::ShaderType::Vertex, shaders::kCubeVs);
  pipeline.PS = Shader(device_, nvrhi::ShaderType::Pixel, shaders::kCubePs);
  pipeline.bindingLayouts = {layout_};
  pipeline.renderState.rasterState.setCullBack().setFrontCounterClockwise(true);
  pipeline.renderState.depthStencilState.depthFunc =
      nvrhi::ComparisonFunc::Greater;  // Reversed depth.
  pipeline_ = device_->createGraphicsPipeline(
      pipeline, framebuffer_->getFramebufferInfo());
}

void CubeScene::Draw(nvrhi::ICommandList* commands, nvrhi::IFramebuffer* target,
                     float angle) {
  const nvrhi::FramebufferInfoEx& info = target->getFramebufferInfo();
  PrepareTarget(info);
  commands->clearTextureFloat(color_, nvrhi::AllSubresources,
                              nvrhi::Color(0.02f, 0.025f, 0.035f, 1.0f));
  commands->clearDepthStencilTexture(depth_, nvrhi::AllSubresources, true, 0.0f,
                                     false, 0);

  const Trs camera = {.position = {0, 1.1f, 2.2f},
                      .rotation = QuatFromEulerDegrees({-26, 0, 0})};
  const float aspect =
      static_cast<float>(info.width) / static_cast<float>(info.height);
  const CubePush push = {
      .clip_from_world =
          PerspectiveReversedZ(glm::radians(50.0f), aspect, 0.1f) *
          glm::inverse(ComposeTrs(camera)),
      .world_from_object =
          ComposeTrs({.rotation = glm::angleAxis(angle, kWorldUp)})};

  nvrhi::GraphicsState state;
  state.pipeline = pipeline_;
  state.framebuffer = framebuffer_;
  state.bindings = {bindings_};
  state.vertexBuffers = {nvrhi::VertexBufferBinding().setBuffer(vertices_)};
  state.viewport.addViewportAndScissorRect(info.getViewport());
  commands->setGraphicsState(state);
  commands->setPushConstants(&push, sizeof(push));
  commands->draw(nvrhi::DrawArguments().setVertexCount(kVertexCount));
  commands->resolveTexture(target->getDesc().colorAttachments[0].texture,
                           nvrhi::AllSubresources, color_,
                           nvrhi::AllSubresources);
}

}  // namespace moengine
