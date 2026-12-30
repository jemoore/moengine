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
constexpr Format kNormalFormat = Format::RG16_SNORM;
constexpr Format kObjectIdFormat = Format::RGBA8_UNORM;

// ---- As in scene_data.slang and scene.slang ------------------------------

struct GpuDirectionalLight {
  Vec4 to_light;
  Vec4 illuminance;
};

struct GpuShadowCascade {
  Mat4 clip_from_world;
  float blend_start;
  float end;
  float texel_size;
  float depth_range;
};

struct FrameConstants {
  Mat4 clip_from_world;
  Mat4 world_from_view;
  Mat4 clip_from_view;
  Vec4 view_scale;
  Vec4 environment;
  std::array<Vec4, 9> diffuse;
  std::array<GpuDirectionalLight, kMaxDirectionalLights> directional_lights;
  std::array<uint32_t, 4> counts;
  std::array<GpuShadowCascade, kShadowCascades> cascades;
  int32_t shadowed_light;
  float light_radius;
  float shadow_bias;
  uint32_t occlusion_scale;
  Vec2 occlusion_tolerance;
  Vec2 first_sample;
  Vec2 pixel_size;
  Vec2 unused;
};
static_assert(sizeof(FrameConstants) ==
              size_t{3} * 64 + (2 + 9 + 2 * kMaxDirectionalLights + 1) * 16 +
                  kShadowCascades * 80 + 48);

struct GpuInstance {
  Mat4 world_from_object;
  Mat4 normal_from_object;
};
static_assert(sizeof(GpuInstance) == 128);

struct GpuLocalLight {
  Vec4 position_range;
  Vec4 intensity_is_spot;
  Vec4 direction_cos_outer;
  float cone_scale;
  int32_t first_view;
  uint32_t is_cube;
  float shadow_bias;
};
static_assert(sizeof(GpuLocalLight) == 64);

struct GpuShadowView {
  Mat4 clip_from_world;
  Vec2 atlas_offset;
  float atlas_scale;
  float size;
  float half_extent;
  float depth_scale;
  Vec2 unused;
};
static_assert(sizeof(GpuShadowView) == 96);

// ---------------------------------------------------------------------------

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

// Where the data of an object is in the buffers.
struct InstancePlace {
  static constexpr uint32_t kNone = ~0u;
  uint32_t instance = kNone;
  uint32_t first_override = 0;
};

// `index` is that in RenderScene::objects.
GpuInstance InstanceOf(const RenderObject& object, size_t index) {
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
  result.normal_from_object[3] =
      Vec4(winding, object.receive_shadows ? 1 : 0, index, 0);
  return result;
}

MaterialFactors Override(MaterialFactors factors,
                         const MaterialOverride& changes) {
  if (const auto& color = changes.base_color) {
    factors.base_color = Vec4(color->r, color->g, color->b, color->a);
  }
  if (changes.emissive) {
    factors.emissive = Vec4(*changes.emissive, factors.emissive.w);
  }
  factors.emissive.w = changes.emissive_strength.value_or(factors.emissive.w);
  factors.metallic = changes.metallic.value_or(factors.metallic);
  factors.roughness = changes.roughness.value_or(factors.roughness);
  factors.normal_strength =
      changes.normal_strength.value_or(factors.normal_strength);
  factors.occlusion_strength =
      changes.occlusion_strength.value_or(factors.occlusion_strength);
  factors.alpha_cutoff = changes.alpha_cutoff.value_or(factors.alpha_cutoff);
  return factors;
}

GpuLocalLight LocalLightOf(const RenderLocalLight& light,
                           const std::optional<LocalShadow>& shadow) {
  const float cos_inner = std::cos(light.inner_angle);
  const float cos_outer = std::cos(light.outer_angle);
  return {
      .position_range = Vec4(light.position, light.range),
      .intensity_is_spot = Vec4(light.intensity, light.is_spot ? 1.0f : 0.0f),
      .direction_cos_outer = Vec4(light.direction, cos_outer),
      // With equal angles, the edge is sharp.
      .cone_scale = 1 / std::max(cos_inner - cos_outer, 1e-4f),
      .first_view =
          shadow ? static_cast<int32_t>(kShadowCascades + shadow->first_view)
                 : -1,
      .is_cube = shadow && shadow->is_cube ? 1u : 0u,
      .shadow_bias = light.shadow_bias};
}

Mat4 ClipFromWorld(const DrawView& view) {
  return view.clip_from_view * view.view_from_world;
}

GpuShadowView ShadowViewOf(const LocalShadowView& view) {
  constexpr float kTexel = 1.0f / kShadowAtlasSize;
  return {.clip_from_world = ClipFromWorld(view.view),
          .atlas_offset = Vec2(view.x, view.y) * kTexel,
          .atlas_scale = static_cast<float>(view.size) * kTexel,
          .size = static_cast<float>(view.size),
          .half_extent = view.half_extent,
          .depth_scale = view.depth_scale,
          .unused = {}};
}

// Makes `buffer` large enough for `count` elements.
void Grow(nvrhi::IDevice* device, nvrhi::BufferHandle& buffer, size_t stride,
          size_t count, const char* name) {
  const size_t capacity = buffer ? buffer->getDesc().byteSize / stride : 0;
  if (buffer && capacity >= count) return;
  buffer = CreateStructuredBuffer(
      device, stride, std::max<size_t>({count, capacity * 2, 256}), name);
}

}  // namespace

SceneRenderer::SceneRenderer(nvrhi::IDevice* device, GpuAssets& assets,
                             GpuTimers& timers, Logger& logger,
                             uint32_t samples)
    : device_(device),
      assets_(assets),
      timers_(timers),
      logger_(logger),
      samples_(samples),
      shadow_pass_(device, assets),
      occlusion_pass_(device, samples),
      line_pass_(device, samples) {
  MO_CHECK(samples == 1 || samples == 4, "unsupported number of samples");
  buffers_.frame = device_->createBuffer(
      nvrhi::BufferDesc()
          .setByteSize(sizeof(FrameConstants))
          .setIsConstantBuffer(true)
          .setDebugName("Frame")
          .enableAutomaticStateTracking(ResourceStates::ConstantBuffer));
  local_lights_ = CreateStructuredBuffer(device_, sizeof(GpuLocalLight),
                                         kMaxLocalLights, "Local lights");
  linear_sampler_ =
      device_->createSampler(nvrhi::SamplerDesc().setAllFilters(true));
  shadow_sampler_ = device_->createSampler(
      nvrhi::SamplerDesc().setAllFilters(true).setReductionType(
          nvrhi::SamplerReductionType::Comparison));

  using Item = nvrhi::BindingLayoutItem;
  frame_layout_ = device_->createBindingLayout(
      nvrhi::BindingLayoutDesc()
          .setVisibility(nvrhi::ShaderType::AllGraphics)
          .setRegisterSpaceAndDescriptorSet(0)
          .addItem(Item::PushConstants(0, sizeof(DrawPush)))
          .addItem(Item::ConstantBuffer(1))
          .addItem(Item::StructuredBuffer_SRV(0))
          .addItem(Item::StructuredBuffer_SRV(1))
          .addItem(Item::StructuredBuffer_SRV(2))
          .addItem(Item::Texture_SRV(3))
          .addItem(Item::Texture_SRV(4))
          .addItem(Item::Texture_SRV(5))
          .addItem(Item::Texture_SRV(6))
          .addItem(Item::Texture_SRV(7))
          .addItem(Item::StructuredBuffer_SRV(8))
          .addItem(Item::Texture_SRV(9))
          .addItem(Item::Texture_SRV(10))
          .addItem(Item::StructuredBuffer_SRV(11))
          .addItem(Item::StructuredBuffer_SRV(12))
          .addItem(Item::Sampler(0))
          .addItem(Item::Sampler(1)));
  CreateScenePipelines();
  CreateObjectIdPipelines();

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
  const auto exists = [](const auto& pipeline) { return pipeline != nullptr; };
  return shadow_pass_.is_usable() && occlusion_pass_.is_usable() &&
         line_pass_.is_usable() && sky_pipeline_ && tonemap_vertex_shader_ &&
         tonemap_pixel_shader_ &&
         std::ranges::all_of(depth_pipelines_, exists) &&
         std::ranges::all_of(scene_pipelines_, exists) &&
         std::ranges::all_of(object_id_pipelines_, exists);
}

size_t SceneRenderer::PipelineIndex(AlphaMode alpha_mode, bool double_sided,
                                    bool mirrored) {
  return static_cast<size_t>(alpha_mode) * 4 + (double_sided ? 2 : 0) +
         (mirrored ? 1 : 0);
}

void SceneRenderer::CreateScenePipelines() {
  nvrhi::FramebufferInfo target;
  target.addColorFormat(kColorFormat)
      .setDepthFormat(Format::D32)
      .setSampleCount(samples_);

  nvrhi::FramebufferInfo depth_target;
  depth_target.addColorFormat(kNormalFormat)
      .setDepthFormat(Format::D32)
      .setSampleCount(samples_);

  // Both passes use the same vertex shader, so that depth is equal.
  nvrhi::GraphicsPipelineDesc desc;
  desc.VS = CreateShader(device_, nvrhi::ShaderType::Vertex, shaders::kSceneVs);
  desc.inputLayout = CreateVertexLayout(device_);
  desc.bindingLayouts = {frame_layout_, assets_.material_layout()};
  const nvrhi::ShaderHandle opaque =
      CreateShader(device_, nvrhi::ShaderType::Pixel, shaders::kScenePs);
  const nvrhi::ShaderHandle normal =
      CreateShader(device_, nvrhi::ShaderType::Pixel, shaders::kNormalPs);
  const nvrhi::ShaderHandle masked_normal =
      CreateShader(device_, nvrhi::ShaderType::Pixel, shaders::kNormalMaskedPs);
  for (const AlphaMode alpha_mode :
       {AlphaMode::kOpaque, AlphaMode::kMask, AlphaMode::kBlend}) {
    for (const bool double_sided : {false, true}) {
      for (const bool mirrored : {false, true}) {
        const bool blend = alpha_mode == AlphaMode::kBlend;
        desc.renderState.rasterState
            .setCullMode(double_sided ? nvrhi::RasterCullMode::None
                                      : nvrhi::RasterCullMode::Back)
            .setFrontCounterClockwise(!mirrored);
        nvrhi::DepthStencilState& depth = desc.renderState.depthStencilState;
        const size_t index = PipelineIndex(alpha_mode, double_sided, mirrored);
        if (!blend) {
          desc.PS = alpha_mode == AlphaMode::kMask ? masked_normal : normal;
          desc.renderState.blendState.targets[0].setBlendEnable(false);
          // Reversed depth.
          depth.setDepthWriteEnable(true).setDepthFunc(
              nvrhi::ComparisonFunc::Greater);
          depth_pipelines_[index] =
              device_->createGraphicsPipeline(desc, depth_target);
        }
        // Holes of masked materials have a different depth already.
        desc.PS = opaque;
        depth.setDepthWriteEnable(false).setDepthFunc(
            blend ? nvrhi::ComparisonFunc::Greater
                  : nvrhi::ComparisonFunc::Equal);
        // The shader has already multiplied the color by alpha.
        desc.renderState.blendState.targets[0]
            .setBlendEnable(blend)
            .setSrcBlend(nvrhi::BlendFactor::One)
            .setDestBlend(nvrhi::BlendFactor::InvSrcAlpha)
            .setSrcBlendAlpha(nvrhi::BlendFactor::One)
            .setDestBlendAlpha(nvrhi::BlendFactor::InvSrcAlpha);
        scene_pipelines_[index] = device_->createGraphicsPipeline(desc, target);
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

void SceneRenderer::CreateObjectIdPipelines() {
  nvrhi::FramebufferInfo target;
  target.addColorFormat(kObjectIdFormat).setDepthFormat(Format::D32);
  nvrhi::GraphicsPipelineDesc desc;
  desc.VS =
      CreateShader(device_, nvrhi::ShaderType::Vertex, shaders::kObjectIdVs);
  desc.PS =
      CreateShader(device_, nvrhi::ShaderType::Pixel, shaders::kObjectIdPs);
  desc.inputLayout = CreateVertexLayout(device_);
  desc.bindingLayouts = {frame_layout_, assets_.material_layout()};
  desc.renderState.depthStencilState.setDepthWriteEnable(true).setDepthFunc(
      nvrhi::ComparisonFunc::Greater);
  for (const AlphaMode alpha_mode :
       {AlphaMode::kOpaque, AlphaMode::kMask, AlphaMode::kBlend}) {
    for (const bool double_sided : {false, true}) {
      for (const bool mirrored : {false, true}) {
        desc.renderState.rasterState
            .setCullMode(double_sided ? nvrhi::RasterCullMode::None
                                      : nvrhi::RasterCullMode::Back)
            .setFrontCounterClockwise(!mirrored);
        object_id_pipelines_[PipelineIndex(alpha_mode, double_sided,
                                           mirrored)] =
            device_->createGraphicsPipeline(desc, target);
      }
    }
  }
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
  normals_ = create(kNormalFormat, samples_, "Scene normals");
  resolved_ =
      samples_ > 1 ? create(kColorFormat, 1, "Resolved scene color") : color_;
  depth_framebuffer_ = device_->createFramebuffer(
      nvrhi::FramebufferDesc().addColorAttachment(normals_).setDepthAttachment(
          depth_));
  framebuffer_ = device_->createFramebuffer(
      nvrhi::FramebufferDesc().addColorAttachment(color_).setDepthAttachment(
          depth_));
  tonemap_bindings_ = device_->createBindingSet(
      nvrhi::BindingSetDesc()
          .addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(uint32_t)))
          .addItem(nvrhi::BindingSetItem::Texture_SRV(0, resolved_)),
      tonemap_layout_);
}

std::optional<SceneRenderer::SunShadows> SceneRenderer::FitSunShadows(
    const RenderScene& scene, float aspect) {
  const size_t count =
      std::min(scene.directional_lights.size(), kMaxDirectionalLights);
  for (size_t i = 0; i < count; ++i) {
    const RenderDirectionalLight& light = scene.directional_lights[i];
    if (!light.cast_shadows || !scene.camera) continue;
    const std::optional<ShadowCascades> cascades =
        FitShadowCascades(*scene.camera, aspect, light);
    if (!cascades) return std::nullopt;
    return SunShadows{.light = i, .cascades = *cascades};
  }
  return std::nullopt;
}

void SceneRenderer::WriteFrame(nvrhi::ICommandList* commands,
                               const RenderScene& scene,
                               const GpuEnvironment& environment,
                               const nvrhi::FramebufferInfoEx& target,
                               const DrawView& view, const Camera& camera,
                               const std::optional<SunShadows>& shadows,
                               uint32_t cluster_words) {
  const bool orthographic = camera.projection == Projection::kOrthographic;
  const Mat4 view_from_clip = glm::inverse(view.clip_from_view);
  FrameConstants frame{};
  frame.clip_from_world = ClipFromWorld(view);
  frame.world_from_view = glm::inverse(view.view_from_world);
  frame.clip_from_view = view.clip_from_view;
  frame.pixel_size = Vec2(2 / static_cast<float>(target.width),
                          2 / static_cast<float>(target.height));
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
                  orthographic ? 1u : 0u, cluster_words};
  frame.shadowed_light = -1;
  if (shadows) {
    const RenderDirectionalLight& settings =
        scene.directional_lights[shadows->light];
    frame.shadowed_light = static_cast<int32_t>(shadows->light);
    frame.light_radius =
        std::tan(std::clamp(settings.angular_size, 0.0f, 1.0f) / 2);
    frame.shadow_bias = settings.shadow_bias;
    for (size_t i = 0; i < kShadowCascades; ++i) {
      const ShadowCascade& cascade = shadows->cascades[i];
      frame.cascades[i] = {.clip_from_world = ClipFromWorld(cascade.view),
                           .blend_start = cascade.blend_start,
                           .end = cascade.end,
                           .texel_size = cascade.texel_size,
                           .depth_range = cascade.depth_range};
    }
  }
  if (OcclusionPass::IsNeeded(scene.environment)) {
    frame.occlusion_scale = OcclusionPass::Scale(scene.environment);
    // Reversed depth is 1 / distance with perspective, and even without.
    frame.occlusion_tolerance =
        orthographic ? Vec2(0, 0.1f * scene.environment.occlusion_radius *
                                   view.clip_from_view[2][2])
                     : Vec2(0.02f, 0);
    frame.first_sample = FirstSampleOffset(samples_);
  }
  commands->writeBuffer(buffers_.frame, &frame, sizeof(frame));
}

void SceneRenderer::ReportLights(const RenderScene& scene,
                                 const LocalShadows& shadows) {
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
  if (shadows.left_out > 0 && !reported_shadows_) {
    logger_.Warning("renderer", "Too many lights have shadows",
                    {{"without_shadows", std::to_string(shadows.left_out)}});
  }
  reported_shadows_ = shadows.left_out > 0;
}

void SceneRenderer::WriteInstances(nvrhi::ICommandList* commands,
                                   const RenderScene& scene,
                                   std::span<DrawList* const> lists) {
  std::vector<InstancePlace> places(scene.objects.size());
  std::vector<GpuInstance> instances;
  std::vector<MaterialFactors> overrides;
  std::vector<std::array<uint32_t, 2>> ids;
  for (DrawList* const list : lists) {
    const auto first = static_cast<uint32_t>(ids.size());
    for (DrawBatch& batch : list->opaque) batch.first_instance += first;
    for (DrawBatch& batch : list->blended) batch.first_instance += first;
    for (size_t i = 0; i < list->instances.size(); ++i) {
      const RenderObject& object = scene.objects[list->instances[i]];
      InstancePlace& place = places[list->instances[i]];
      if (place.instance == InstancePlace::kNone) {
        place = {.instance = static_cast<uint32_t>(instances.size()),
                 .first_override = static_cast<uint32_t>(overrides.size())};
        instances.push_back(InstanceOf(object, list->instances[i]));
        for (size_t slot = 0; slot < object.overrides.size(); ++slot) {
          const DrawMaterial material = assets_.FindMaterial(
              slot < object.materials.size() ? object.materials[slot]
                                             : AssetId());
          overrides.push_back(Override(assets_.material(material.index).factors,
                                       object.overrides[slot]));
        }
      }
      const uint32_t slot = list->material_slots[i];
      ids.push_back({place.instance, slot < object.overrides.size()
                                         ? place.first_override + slot + 1
                                         : 0});
    }
  }
  Grow(device_, buffers_.instances, sizeof(GpuInstance), instances.size(),
       "Instances");
  Grow(device_, buffers_.instance_ids, sizeof(ids[0]), ids.size(),
       "Instance ids");
  Grow(device_, buffers_.material_overrides, sizeof(MaterialFactors),
       overrides.size(), "Material overrides");
  if (ids.empty()) return;
  commands->writeBuffer(buffers_.instances, instances.data(),
                        instances.size() * sizeof(GpuInstance));
  commands->writeBuffer(buffers_.instance_ids, ids.data(),
                        ids.size() * sizeof(ids[0]));
  if (!overrides.empty()) {
    commands->writeBuffer(buffers_.material_overrides, overrides.data(),
                          overrides.size() * sizeof(MaterialFactors));
  }
}

void SceneRenderer::WriteLights(nvrhi::ICommandList* commands,
                                const RenderScene& scene,
                                const LocalShadows& shadows,
                                const LightClusters& clusters) {
  std::vector<GpuLocalLight> data;
  data.reserve(shadows.lights.size());
  for (size_t i = 0; i < shadows.lights.size(); ++i) {
    data.push_back(LocalLightOf(scene.local_lights[i], shadows.lights[i]));
  }
  if (!data.empty()) {
    commands->writeBuffer(local_lights_, data.data(),
                          data.size() * sizeof(GpuLocalLight));
  }
  Grow(device_, light_masks_, sizeof(uint32_t), clusters.masks.size(),
       "Light masks");
  if (!clusters.masks.empty()) {
    commands->writeBuffer(light_masks_, clusters.masks.data(),
                          clusters.masks.size() * sizeof(uint32_t));
  }
}

void SceneRenderer::WriteShadowViews(
    nvrhi::ICommandList* commands, const std::optional<SunShadows>& sun_shadows,
    const LocalShadows& local_shadows) {
  std::vector<GpuShadowView> data(kShadowCascades);
  if (sun_shadows) {
    for (size_t i = 0; i < kShadowCascades; ++i) {
      data[i].clip_from_world = ClipFromWorld(sun_shadows->cascades[i].view);
    }
  }
  for (const LocalShadowView& view : local_shadows.views) {
    data.push_back(ShadowViewOf(view));
  }
  Grow(device_, buffers_.shadow_views, sizeof(GpuShadowView), data.size(),
       "Shadow views");
  commands->writeBuffer(buffers_.shadow_views, data.data(),
                        data.size() * sizeof(GpuShadowView));
}

void SceneRenderer::UpdateBindings(const GpuEnvironment& environment,
                                   const ShadowPass::Maps& shadow_maps,
                                   const OcclusionPass::Maps& occlusion_maps) {
  const std::array<nvrhi::ResourceHandle, 11> needed = {
      buffers_.instances.Get(),
      buffers_.instance_ids.Get(),
      buffers_.shadow_views.Get(),
      environment.sky.Get(),
      environment.specular.Get(),
      shadow_maps.cascades,
      shadow_maps.atlas,
      occlusion_maps.occlusion,
      occlusion_maps.depth,
      light_masks_.Get(),
      buffers_.material_overrides.Get()};
  if (frame_bindings_ && bound_ == needed) return;
  bound_ = needed;
  using Item = nvrhi::BindingSetItem;
  frame_bindings_ = device_->createBindingSet(
      nvrhi::BindingSetDesc()
          .addItem(Item::PushConstants(0, sizeof(DrawPush)))
          .addItem(Item::ConstantBuffer(1, buffers_.frame))
          .addItem(Item::StructuredBuffer_SRV(0, buffers_.instances))
          .addItem(Item::StructuredBuffer_SRV(1, buffers_.instance_ids))
          .addItem(Item::StructuredBuffer_SRV(2, local_lights_))
          .addItem(Item::Texture_SRV(3, environment.sky))
          .addItem(Item::Texture_SRV(4, environment.specular))
          .addItem(Item::Texture_SRV(5, brdf_table_))
          .addItem(Item::Texture_SRV(6, shadow_maps.cascades))
          .addItem(Item::Texture_SRV(7, shadow_maps.atlas))
          .addItem(Item::StructuredBuffer_SRV(8, buffers_.shadow_views))
          .addItem(Item::Texture_SRV(9, occlusion_maps.occlusion))
          .addItem(Item::Texture_SRV(10, occlusion_maps.depth))
          .addItem(Item::StructuredBuffer_SRV(11, light_masks_))
          .addItem(Item::StructuredBuffer_SRV(12, buffers_.material_overrides))
          .addItem(Item::Sampler(0, linear_sampler_))
          .addItem(Item::Sampler(1, shadow_sampler_)),
      frame_layout_);
}

void SceneRenderer::DrawBatches(
    nvrhi::ICommandList* commands, nvrhi::IFramebuffer* framebuffer,
    std::span<const nvrhi::GraphicsPipelineHandle> pipelines,
    std::span<const DrawBatch> batches) {
  for (const DrawBatch& batch : batches) {
    nvrhi::GraphicsState state;
    state.pipeline = pipelines[PipelineIndex(
        batch.alpha_mode, batch.double_sided, batch.mirrored)];
    state.framebuffer = framebuffer;
    state.bindings = {frame_bindings_,
                      assets_.material(batch.material).bindings};
    state.viewport.addViewportAndScissorRect(
        framebuffer->getFramebufferInfo().getViewport());
    DrawMeshBatch(commands, state, batch, 0);
  }
}

void SceneRenderer::Draw(nvrhi::ICommandList* commands,
                         const RenderScene& scene,
                         nvrhi::IFramebuffer* target) {
  MO_CHECK(scene.camera.has_value(), "the scene has no camera");
  const RenderCamera& camera = *scene.camera;
  const nvrhi::FramebufferInfoEx& info = target->getFramebufferInfo();
  if (!brdf_table_) brdf_table_ = CreateBrdfTable(device_, commands);
  PrepareTargets(info);

  const float aspect =
      static_cast<float>(info.width) / static_cast<float>(info.height);
  const DrawView view = {.view_from_world = camera.view_from_world,
                         .clip_from_view = camera.ClipFromView(aspect)};
  const std::optional<SunShadows> sun_shadows = FitSunShadows(scene, aspect);
  std::array<DrawList, kShadowCascades> cascade_lists;
  if (sun_shadows) {
    for (size_t i = 0; i < kShadowCascades; ++i) {
      cascade_lists[i] = BuildShadowList(
          scene.objects, sun_shadows->cascades[i].view, assets_);
    }
  }
  const auto local_lights =
      std::span(scene.local_lights)
          .first(std::min(scene.local_lights.size(), kMaxLocalLights));
  const LightClusters clusters =
      BuildLightClusters(camera, aspect, local_lights);
  const LocalShadows local_shadows =
      PlaceLocalShadows(camera, aspect, local_lights);
  std::vector<DrawList> atlas_lists;
  atlas_lists.reserve(local_shadows.views.size());
  for (const LocalShadowView& shadow_view : local_shadows.views) {
    atlas_lists.push_back(
        BuildShadowList(scene.objects, shadow_view.view, assets_));
  }
  ReportLights(scene, local_shadows);
  DrawList list = BuildDrawList(scene.objects, view, assets_);
  const GpuEnvironment& environment =
      assets_.FindEnvironment(scene.environment.hdri.id);
  WriteFrame(commands, scene, environment, info, view, camera.settings,
             sun_shadows, clusters.words);
  std::vector<DrawList*> lists = {&list};
  for (DrawList& other : cascade_lists) lists.push_back(&other);
  for (DrawList& other : atlas_lists) lists.push_back(&other);
  WriteInstances(commands, scene, lists);
  WriteLights(commands, scene, local_shadows, clusters);
  WriteShadowViews(commands, sun_shadows, local_shadows);
  UpdateBindings(
      environment,
      shadow_pass_.PrepareMaps(commands, sun_shadows.has_value(),
                               !local_shadows.views.empty()),
      occlusion_pass_.PrepareMaps(info.width, info.height, scene.environment));

  if (sun_shadows || !local_shadows.views.empty()) {
    // As one step, since the GPU may work on both at the same time.
    timers_.Measure(commands, "Shadows", [&] {
      if (sun_shadows) {
        shadow_pass_.DrawCascades(commands, buffers_, cascade_lists);
      }
      if (!local_shadows.views.empty()) {
        shadow_pass_.DrawAtlas(commands, buffers_, local_shadows.views,
                               atlas_lists);
      }
    });
  }
  timers_.Measure(commands, "Depth and normals",
                  [&] { DrawDepth(commands, list); });
  if (OcclusionPass::IsNeeded(scene.environment)) {
    timers_.Measure(commands, "Occlusion", [&] {
      occlusion_pass_.Draw(commands, depth_, normals_, view.clip_from_view,
                           scene.environment);
    });
  }
  timers_.Measure(commands, "Scene", [&] {
    DrawColor(commands, list, scene.environment.sky_visible);
  });
  timers_.Measure(commands, "Tonemap", [&] {
    DrawTonemapped(commands, target, camera.settings.tonemapper);
  });
  if (!scene.lines.empty()) {
    // About two pixels, so that the edges of a surface do not hide lines on
    // them. Depth is 1 / distance with perspective, and even without.
    const Vec2 tolerance =
        camera.settings.projection == Projection::kOrthographic
            ? Vec2(0, 0.004f * camera.settings.ortho_size *
                          view.clip_from_view[2][2])
            : Vec2(0.002f, 0);
    timers_.Measure(commands, "Lines", [&] {
      line_pass_.Draw(commands, scene.lines, ClipFromWorld(view), tolerance,
                      depth_, target);
    });
  }
}

nvrhi::ITexture* SceneRenderer::DrawObjectId(nvrhi::ICommandList* commands,
                                             const RenderScene& scene,
                                             uint32_t width, uint32_t height,
                                             uint32_t x, uint32_t y) {
  MO_CHECK(scene.camera.has_value(), "the scene has no camera");
  if (!object_id_framebuffer_) {
    const auto create = [&](Format format, const char* name) {
      return device_->createTexture(
          nvrhi::TextureDesc()
              .setFormat(format)
              .setIsRenderTarget(true)
              .setDebugName(name)
              .enableAutomaticStateTracking(
                  format == Format::D32 ? ResourceStates::DepthWrite
                                        : ResourceStates::RenderTarget));
    };
    object_id_ = create(kObjectIdFormat, "Object number");
    const nvrhi::TextureHandle depth = create(Format::D32, "Object depth");
    if (!object_id_ || !depth) return nullptr;
    object_id_framebuffer_ =
        device_->createFramebuffer(nvrhi::FramebufferDesc()
                                       .addColorAttachment(object_id_)
                                       .setDepthAttachment(depth));
  }
  if (!brdf_table_) brdf_table_ = CreateBrdfTable(device_, commands);

  // The pixel covers the whole target, so everything else is outside the view.
  const Vec2 size(width, height);
  const Vec2 place = (Vec2(x, y) + 0.5f) / size * 2.0f - 1.0f;
  Mat4 zoom(1);
  zoom[0][0] = size.x;
  zoom[1][1] = size.y;
  zoom[3] = Vec4(-place.x * size.x, place.y * size.y, 0, 1);
  const DrawView view = {
      .view_from_world = scene.camera->view_from_world,
      .clip_from_view = zoom * scene.camera->ClipFromView(size.x / size.y)};
  DrawList list = BuildDrawList(scene.objects, view, assets_);

  // Without lights and all that.
  RenderScene rest;
  rest.environment.occlusion = false;
  const GpuEnvironment& environment = assets_.FindEnvironment(AssetId());
  const nvrhi::FramebufferInfoEx& info =
      object_id_framebuffer_->getFramebufferInfo();
  const float aspect = size.x / size.y;
  WriteFrame(commands, rest, environment, info, view, scene.camera->settings,
             std::nullopt, 0);
  std::array<DrawList*, 1> lists = {&list};
  WriteInstances(commands, scene, lists);
  WriteLights(commands, rest, {},
              BuildLightClusters(*scene.camera, aspect, {}));
  WriteShadowViews(commands, std::nullopt, {});
  UpdateBindings(environment, shadow_pass_.PrepareMaps(commands, false, false),
                 occlusion_pass_.PrepareMaps(1, 1, rest.environment));

  commands->clearTextureFloat(object_id_, nvrhi::AllSubresources,
                              nvrhi::Color(0));
  commands->clearDepthStencilTexture(
      object_id_framebuffer_->getDesc().depthAttachment.texture,
      nvrhi::AllSubresources, true, 0, false, 0);
  DrawBatches(commands, object_id_framebuffer_, object_id_pipelines_,
              list.opaque);
  DrawBatches(commands, object_id_framebuffer_, object_id_pipelines_,
              list.blended);
  return object_id_;
}

void SceneRenderer::DrawDepth(nvrhi::ICommandList* commands,
                              const DrawList& list) {
  commands->clearTextureFloat(normals_, nvrhi::AllSubresources,
                              nvrhi::Color(0));
  commands->clearDepthStencilTexture(depth_, nvrhi::AllSubresources, true, 0,
                                     false, 0);
  DrawBatches(commands, depth_framebuffer_, depth_pipelines_, list.opaque);
}

void SceneRenderer::DrawColor(nvrhi::ICommandList* commands,
                              const DrawList& list, bool sky_visible) {
  commands->clearTextureFloat(color_, nvrhi::AllSubresources,
                              nvrhi::Color(0, 0, 0, 1));
  DrawBatches(commands, framebuffer_, scene_pipelines_, list.opaque);
  if (sky_visible) {
    nvrhi::GraphicsState state;
    state.pipeline = sky_pipeline_;
    state.framebuffer = framebuffer_;
    state.bindings = {frame_bindings_};
    state.viewport.addViewportAndScissorRect(
        framebuffer_->getFramebufferInfo().getViewport());
    commands->setGraphicsState(state);
    const DrawPush unused;
    commands->setPushConstants(&unused, sizeof(unused));
    commands->draw(nvrhi::DrawArguments().setVertexCount(3));
  }
  DrawBatches(commands, framebuffer_, scene_pipelines_, list.blended);
  if (samples_ > 1) {
    commands->resolveTexture(resolved_, nvrhi::AllSubresources, color_,
                             nvrhi::AllSubresources);
  }
}

void SceneRenderer::DrawTonemapped(nvrhi::ICommandList* commands,
                                   nvrhi::IFramebuffer* target,
                                   Tonemapper tonemapper) {
  nvrhi::GraphicsState state;
  state.pipeline = tonemap_pipeline_;
  state.framebuffer = target;
  state.bindings = {tonemap_bindings_};
  state.viewport.addViewportAndScissorRect(
      target->getFramebufferInfo().getViewport());
  commands->setGraphicsState(state);
  const auto push = static_cast<uint32_t>(tonemapper);
  commands->setPushConstants(&push, sizeof(push));
  commands->draw(nvrhi::DrawArguments().setVertexCount(3));
}

}  // namespace moengine
