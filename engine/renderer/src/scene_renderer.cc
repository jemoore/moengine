#include "scene_renderer.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "brdf_table.h"
#include "moengine/core/check.h"
#include "moengine/core/math.h"
#include "shaders/scene.h"
#include "shaders/tonemap.h"

namespace moengine {
namespace {

using nvrhi::Format;
using nvrhi::ResourceStates;

constexpr Format kColorFormat = Format::RGBA16_FLOAT;

// ---- As in scene.slang ----------------------------------------------------

struct GpuDirectionalLight {
  Vec4 to_light;
  Vec4 illuminance;
};

struct FrameConstants {
  Mat4 clip_from_world;
  Mat4 world_from_view;
  Vec4 view_scale;
  Vec4 environment;
  std::array<Vec4, 9> diffuse;
  std::array<GpuDirectionalLight, kMaxDirectionalLights> directional_lights;
  std::array<uint32_t, 4> counts;
};
static_assert(sizeof(FrameConstants) ==
              size_t{2} * 64 + (2 + 9 + 2 * kMaxDirectionalLights + 1) * 16);

struct GpuInstance {
  Mat4 world_from_object;
  Mat4 normal_from_object;
};
static_assert(sizeof(GpuInstance) == 128);

struct GpuLocalLight {
  Vec4 position_range;
  Vec4 intensity_is_spot;
  Vec4 direction_cos_outer;
  Vec4 spot_scale;
};
static_assert(sizeof(GpuLocalLight) == 64);

// ---------------------------------------------------------------------------

nvrhi::ShaderHandle CreateShader(nvrhi::IDevice* device, nvrhi::ShaderType type,
                                 std::span<const uint32_t> code) {
  return device->createShader(nvrhi::ShaderDesc().setShaderType(type),
                              code.data(), code.size_bytes());
}

nvrhi::BufferHandle CreateStructuredBuffer(nvrhi::IDevice* device,
                                           size_t stride, size_t count,
                                           const char* name) {
  return device->createBuffer(
      nvrhi::BufferDesc()
          .setByteSize(stride * count)
          .setStructStride(static_cast<uint32_t>(stride))
          .setDebugName(name)
          .enableAutomaticStateTracking(ResourceStates::ShaderResource));
}

GpuInstance InstanceOf(const RenderObject& object) {
  const Mat3 world(object.world_from_object);
  // The inverse of the transpose, times the determinant. This also works for
  // flat objects, which have no inverse.
  Mat3 normals(glm::cross(world[1], world[2]), glm::cross(world[2], world[0]),
               glm::cross(world[0], world[1]));
  const float winding = glm::dot(world[0], normals[0]) < 0 ? -1.0f : 1.0f;
  // Only the direction matters, so keep the numbers in a safe range.
  float largest = 0;
  for (int i = 0; i < 3; ++i) {
    const Vec3 column = glm::abs(normals[i]);
    largest = std::max({largest, column.x, column.y, column.z});
  }
  normals *= largest > 0 && std::isfinite(largest) ? winding / largest : 0.0f;
  GpuInstance result{.world_from_object = object.world_from_object,
                     .normal_from_object = Mat4(normals)};
  result.normal_from_object[3] = Vec4(winding, 0, 0, 0);
  return result;
}

GpuLocalLight LocalLightOf(const RenderLocalLight& light) {
  const float cos_inner = std::cos(light.inner_angle);
  const float cos_outer = std::cos(light.outer_angle);
  return {
      .position_range = Vec4(light.position, light.range),
      .intensity_is_spot = Vec4(light.intensity, light.is_spot ? 1.0f : 0.0f),
      .direction_cos_outer = Vec4(light.direction, cos_outer),
      // With equal angles, the edge is sharp.
      .spot_scale = Vec4(1 / std::max(cos_inner - cos_outer, 1e-4f), 0, 0, 0)};
}

}  // namespace

SceneRenderer::SceneRenderer(nvrhi::IDevice* device, GpuAssets& assets,
                             Logger& logger, uint32_t samples)
    : device_(device), assets_(assets), logger_(logger), samples_(samples) {
  MO_CHECK(samples == 1 || samples == 4, "unsupported number of samples");
  frame_ = device_->createBuffer(
      nvrhi::BufferDesc()
          .setByteSize(sizeof(FrameConstants))
          .setIsConstantBuffer(true)
          .setDebugName("Frame")
          .enableAutomaticStateTracking(ResourceStates::ConstantBuffer));
  local_lights_ = CreateStructuredBuffer(device_, sizeof(GpuLocalLight),
                                         kMaxLocalLights, "Local lights");
  linear_sampler_ =
      device_->createSampler(nvrhi::SamplerDesc().setAllFilters(true));

  using Item = nvrhi::BindingLayoutItem;
  frame_layout_ = device_->createBindingLayout(
      nvrhi::BindingLayoutDesc()
          .setVisibility(nvrhi::ShaderType::AllGraphics)
          .setRegisterSpaceAndDescriptorSet(0)
          .addItem(Item::PushConstants(0, sizeof(uint32_t)))
          .addItem(Item::ConstantBuffer(1))
          .addItem(Item::StructuredBuffer_SRV(0))
          .addItem(Item::StructuredBuffer_SRV(1))
          .addItem(Item::Texture_SRV(2))
          .addItem(Item::Texture_SRV(3))
          .addItem(Item::Texture_SRV(4))
          .addItem(Item::Sampler(0)));
  CreateScenePipelines();

  tonemap_layout_ = device_->createBindingLayout(
      nvrhi::BindingLayoutDesc()
          .setVisibility(nvrhi::ShaderType::Pixel)
          .addItem(Item::PushConstants(0, sizeof(uint32_t)))
          .addItem(Item::Texture_SRV(0)));
  tonemap_vertex_shader_ =
      CreateShader(device_, nvrhi::ShaderType::Vertex, shaders::kTonemapVs);
  tonemap_pixel_shader_ =
      CreateShader(device_, nvrhi::ShaderType::Pixel, shaders::kTonemapPs);
}

bool SceneRenderer::is_usable() const {
  return sky_pipeline_ && tonemap_vertex_shader_ && tonemap_pixel_shader_ &&
         std::ranges::all_of(scene_pipelines_, [](const auto& pipeline) {
           return pipeline != nullptr;
         });
}

size_t SceneRenderer::PipelineIndex(AlphaMode alpha_mode, bool double_sided,
                                    bool mirrored) {
  return static_cast<size_t>(alpha_mode) * 4 + (double_sided ? 2 : 0) +
         (mirrored ? 1 : 0);
}

void SceneRenderer::CreateScenePipelines() {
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

  nvrhi::FramebufferInfo target;
  target.addColorFormat(kColorFormat)
      .setDepthFormat(Format::D32)
      .setSampleCount(samples_);

  nvrhi::GraphicsPipelineDesc desc;
  desc.VS = CreateShader(device_, nvrhi::ShaderType::Vertex, shaders::kSceneVs);
  desc.inputLayout = device_->createInputLayout(
      attributes.data(), static_cast<uint32_t>(attributes.size()));
  desc.bindingLayouts = {frame_layout_, assets_.material_layout()};
  const nvrhi::ShaderHandle opaque =
      CreateShader(device_, nvrhi::ShaderType::Pixel, shaders::kScenePs);
  const nvrhi::ShaderHandle masked =
      CreateShader(device_, nvrhi::ShaderType::Pixel, shaders::kSceneMaskedPs);
  for (const AlphaMode alpha_mode :
       {AlphaMode::kOpaque, AlphaMode::kMask, AlphaMode::kBlend}) {
    for (const bool double_sided : {false, true}) {
      for (const bool mirrored : {false, true}) {
        const bool blend = alpha_mode == AlphaMode::kBlend;
        desc.PS = alpha_mode == AlphaMode::kMask ? masked : opaque;
        desc.renderState.rasterState
            .setCullMode(double_sided ? nvrhi::RasterCullMode::None
                                      : nvrhi::RasterCullMode::Back)
            .setFrontCounterClockwise(!mirrored);
        desc.renderState.depthStencilState.setDepthWriteEnable(!blend)
            .setDepthFunc(nvrhi::ComparisonFunc::Greater);  // Reversed depth.
        // The shader has already multiplied the color by alpha.
        desc.renderState.blendState.targets[0]
            .setBlendEnable(blend)
            .setSrcBlend(nvrhi::BlendFactor::One)
            .setDestBlend(nvrhi::BlendFactor::InvSrcAlpha)
            .setSrcBlendAlpha(nvrhi::BlendFactor::One)
            .setDestBlendAlpha(nvrhi::BlendFactor::InvSrcAlpha);
        scene_pipelines_[PipelineIndex(alpha_mode, double_sided, mirrored)] =
            device_->createGraphicsPipeline(desc, target);
      }
    }
  }

  nvrhi::GraphicsPipelineDesc sky;
  sky.VS = CreateShader(device_, nvrhi::ShaderType::Vertex, shaders::kSkyVs);
  sky.PS = CreateShader(device_, nvrhi::ShaderType::Pixel, shaders::kSkyPs);
  sky.bindingLayouts = {frame_layout_};
  sky.renderState.rasterState.setCullNone();
  sky.renderState.depthStencilState.setDepthWriteEnable(false).setDepthFunc(
      nvrhi::ComparisonFunc::GreaterOrEqual);
  sky_pipeline_ = device_->createGraphicsPipeline(sky, target);
}

void SceneRenderer::PrepareTargets(const nvrhi::FramebufferInfoEx& info) {
  if (!tonemap_pipeline_ || tonemap_format_ != info.colorFormats[0]) {
    tonemap_format_ = info.colorFormats[0];
    nvrhi::GraphicsPipelineDesc desc;
    desc.VS = tonemap_vertex_shader_;
    desc.PS = tonemap_pixel_shader_;
    desc.bindingLayouts = {tonemap_layout_};
    desc.renderState.rasterState.setCullNone();
    desc.renderState.depthStencilState.setDepthTestEnable(false)
        .setDepthWriteEnable(false);
    tonemap_pipeline_ = device_->createGraphicsPipeline(desc, info);
  }
  if (color_ && color_->getDesc().width == info.width &&
      color_->getDesc().height == info.height) {
    return;
  }
  const auto create = [&](Format format, uint32_t samples, const char* name) {
    return device_->createTexture(
        nvrhi::TextureDesc()
            .setWidth(info.width)
            .setHeight(info.height)
            .setSampleCount(samples)
            .setDimension(samples > 1 ? nvrhi::TextureDimension::Texture2DMS
                                      : nvrhi::TextureDimension::Texture2D)
            .setFormat(format)
            .setIsRenderTarget(true)
            .setDebugName(name)
            .enableAutomaticStateTracking(format == Format::D32
                                              ? ResourceStates::DepthWrite
                                              : ResourceStates::RenderTarget));
  };
  color_ = create(kColorFormat, samples_, "Scene color");
  depth_ = create(Format::D32, samples_, "Scene depth");
  resolved_ =
      samples_ > 1 ? create(kColorFormat, 1, "Resolved scene color") : color_;
  framebuffer_ = device_->createFramebuffer(
      nvrhi::FramebufferDesc().addColorAttachment(color_).setDepthAttachment(
          depth_));
  tonemap_bindings_ = device_->createBindingSet(
      nvrhi::BindingSetDesc()
          .addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(uint32_t)))
          .addItem(nvrhi::BindingSetItem::Texture_SRV(0, resolved_)),
      tonemap_layout_);
}

void SceneRenderer::WriteFrame(nvrhi::ICommandList* commands,
                               const RenderScene& scene,
                               const GpuEnvironment& environment,
                               const Mat4& view_from_clip, const DrawView& view,
                               const Camera& camera) {
  const bool orthographic = camera.projection == Projection::kOrthographic;
  FrameConstants frame{};
  frame.clip_from_world = view.clip_from_view * view.view_from_world;
  frame.world_from_view = glm::inverse(view.view_from_world);
  if (!orthographic) {
    frame.view_scale = Vec4(view_from_clip[0][0], view_from_clip[1][1], 0, 0);
  }
  frame.environment =
      Vec4(scene.environment.intensity, std::sin(scene.environment.rotation),
           std::cos(scene.environment.rotation), std::exp2(camera.exposure));
  for (size_t i = 0; i < frame.diffuse.size(); ++i) {
    frame.diffuse[i] = Vec4(environment.diffuse[i], 0);
  }
  const size_t directional =
      std::min(scene.directional_lights.size(), kMaxDirectionalLights);
  for (size_t i = 0; i < directional; ++i) {
    const RenderDirectionalLight& light = scene.directional_lights[i];
    frame.directional_lights[i] = {.to_light = Vec4(-light.direction, 0),
                                   .illuminance = Vec4(light.illuminance, 0)};
  }
  frame.counts = {static_cast<uint32_t>(directional),
                  static_cast<uint32_t>(
                      std::min(scene.local_lights.size(), kMaxLocalLights)),
                  orthographic ? 1u : 0u, 0};
  commands->writeBuffer(frame_, &frame, sizeof(frame));

  const bool too_many =
      scene.directional_lights.size() > kMaxDirectionalLights ||
      scene.local_lights.size() > kMaxLocalLights;
  if (too_many && !reported_lights_) {
    logger_.Warning(
        "renderer", "Too many lights. Only the first ones are used",
        {{"directional", std::to_string(scene.directional_lights.size())},
         {"directional_limit", std::to_string(kMaxDirectionalLights)},
         {"local", std::to_string(scene.local_lights.size())},
         {"local_limit", std::to_string(kMaxLocalLights)}});
  }
  reported_lights_ = too_many;
}

void SceneRenderer::WriteInstances(nvrhi::ICommandList* commands,
                                   const RenderScene& scene,
                                   std::span<const uint32_t> instances) {
  const size_t capacity =
      instances_ ? instances_->getDesc().byteSize / sizeof(GpuInstance) : 0;
  if (capacity < std::max<size_t>(instances.size(), 1)) {
    instances_ = CreateStructuredBuffer(
        device_, sizeof(GpuInstance),
        std::max<size_t>({instances.size(), capacity * 2, 256}), "Instances");
  }
  if (instances.empty()) return;
  std::vector<GpuInstance> data;
  data.reserve(instances.size());
  for (const uint32_t object : instances) {
    data.push_back(InstanceOf(scene.objects[object]));
  }
  commands->writeBuffer(instances_, data.data(),
                        data.size() * sizeof(GpuInstance));
}

void SceneRenderer::WriteLights(nvrhi::ICommandList* commands,
                                const RenderScene& scene) {
  std::vector<GpuLocalLight> data;
  for (const RenderLocalLight& light : scene.local_lights) {
    if (data.size() == kMaxLocalLights) break;
    data.push_back(LocalLightOf(light));
  }
  if (data.empty()) return;
  commands->writeBuffer(local_lights_, data.data(),
                        data.size() * sizeof(GpuLocalLight));
}

void SceneRenderer::UpdateBindings(const GpuEnvironment& environment) {
  const std::array<nvrhi::ResourceHandle, 3> needed = {
      instances_.Get(), environment.sky.Get(), environment.specular.Get()};
  if (frame_bindings_ && bound_ == needed) return;
  bound_ = needed;
  using Item = nvrhi::BindingSetItem;
  frame_bindings_ = device_->createBindingSet(
      nvrhi::BindingSetDesc()
          .addItem(Item::PushConstants(0, sizeof(uint32_t)))
          .addItem(Item::ConstantBuffer(1, frame_))
          .addItem(Item::StructuredBuffer_SRV(0, instances_))
          .addItem(Item::StructuredBuffer_SRV(1, local_lights_))
          .addItem(Item::Texture_SRV(2, environment.sky))
          .addItem(Item::Texture_SRV(3, environment.specular))
          .addItem(Item::Texture_SRV(4, brdf_table_))
          .addItem(Item::Sampler(0, linear_sampler_)),
      frame_layout_);
}

void SceneRenderer::DrawBatches(nvrhi::ICommandList* commands,
                                std::span<const DrawBatch> batches) {
  for (const DrawBatch& batch : batches) {
    const GpuMesh& mesh = assets_.mesh(batch.mesh);
    nvrhi::GraphicsState state;
    state.pipeline = scene_pipelines_[PipelineIndex(
        batch.alpha_mode, batch.double_sided, batch.mirrored)];
    state.framebuffer = framebuffer_;
    state.bindings = {frame_bindings_,
                      assets_.material(batch.material).bindings};
    state.vertexBuffers = {
        nvrhi::VertexBufferBinding().setBuffer(mesh.vertices)};
    state.indexBuffer = nvrhi::IndexBufferBinding()
                            .setBuffer(mesh.indices)
                            .setFormat(Format::R32_UINT);
    state.viewport.addViewportAndScissorRect(
        framebuffer_->getFramebufferInfo().getViewport());
    commands->setGraphicsState(state);
    commands->setPushConstants(&batch.first_instance,
                               sizeof(batch.first_instance));
    commands->drawIndexed(nvrhi::DrawArguments()
                              .setVertexCount(batch.index_count)
                              .setInstanceCount(batch.instance_count)
                              .setStartIndexLocation(batch.first_index));
  }
}

void SceneRenderer::Draw(nvrhi::ICommandList* commands,
                         const RenderScene& scene,
                         nvrhi::IFramebuffer* target) {
  MO_CHECK(scene.camera.has_value(), "the scene has no camera");
  const RenderCamera& camera = *scene.camera;
  const nvrhi::FramebufferInfoEx& info = target->getFramebufferInfo();
  assets_.Begin(commands);
  if (!brdf_table_) brdf_table_ = CreateBrdfTable(device_, commands);
  PrepareTargets(info);

  const DrawView view = {
      .view_from_world = camera.view_from_world,
      .clip_from_view = camera.ClipFromView(static_cast<float>(info.width) /
                                            static_cast<float>(info.height))};
  const DrawList list = BuildDrawList(scene.objects, view, assets_);
  const GpuEnvironment& environment =
      assets_.FindEnvironment(scene.environment.hdri.id);
  WriteFrame(commands, scene, environment, glm::inverse(view.clip_from_view),
             view, camera.settings);
  WriteInstances(commands, scene, list.instances);
  WriteLights(commands, scene);
  UpdateBindings(environment);

  commands->beginMarker("Scene");
  commands->clearTextureFloat(color_, nvrhi::AllSubresources,
                              nvrhi::Color(0, 0, 0, 1));
  commands->clearDepthStencilTexture(depth_, nvrhi::AllSubresources, true, 0,
                                     false, 0);
  DrawBatches(commands, list.opaque);
  const uint32_t unused = 0;
  if (scene.environment.sky_visible) {
    nvrhi::GraphicsState state;
    state.pipeline = sky_pipeline_;
    state.framebuffer = framebuffer_;
    state.bindings = {frame_bindings_};
    state.viewport.addViewportAndScissorRect(info.getViewport());
    commands->setGraphicsState(state);
    commands->setPushConstants(&unused, sizeof(unused));
    commands->draw(nvrhi::DrawArguments().setVertexCount(3));
  }
  DrawBatches(commands, list.blended);
  if (samples_ > 1) {
    commands->resolveTexture(resolved_, nvrhi::AllSubresources, color_,
                             nvrhi::AllSubresources);
  }
  commands->endMarker();

  commands->beginMarker("Tonemap");
  nvrhi::GraphicsState state;
  state.pipeline = tonemap_pipeline_;
  state.framebuffer = target;
  state.bindings = {tonemap_bindings_};
  state.viewport.addViewportAndScissorRect(info.getViewport());
  commands->setGraphicsState(state);
  const auto tonemapper = static_cast<uint32_t>(camera.settings.tonemapper);
  commands->setPushConstants(&tonemapper, sizeof(tonemapper));
  commands->draw(nvrhi::DrawArguments().setVertexCount(3));
  commands->endMarker();
}

}  // namespace moengine
