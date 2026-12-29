#include "occlusion_pass.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

#include "scene_data.h"
#include "shaders/occlusion.h"

namespace moengine {
namespace {

using nvrhi::Format;

// The largest reach as a share of the height of the picture.
constexpr float kMaxReach = 0.15f;

// As in occlusion.slang.
struct OcclusionPush {
  Vec4 view_from_depth;
  Vec2 view_scale;
  Vec2 pixel_size;
  std::array<uint32_t, 2> size;
  Vec2 sample_offset;
  uint32_t scale;
  uint32_t is_orthographic;
  float radius;
  float strength;
  float texels_per_meter;
  float max_radius;
  Vec2 unused;
};
static_assert(sizeof(OcclusionPush) == 80);

nvrhi::ComputePipelineHandle CreatePipeline(nvrhi::IDevice* device,
                                            nvrhi::IBindingLayout* layout,
                                            std::span<const uint32_t> code) {
  const nvrhi::ShaderHandle shader =
      CreateShader(device, nvrhi::ShaderType::Compute, code);
  if (!shader) return nullptr;
  return device->createComputePipeline(
      nvrhi::ComputePipelineDesc().setComputeShader(shader).addBindingLayout(
          layout));
}

}  // namespace

OcclusionPass::OcclusionPass(nvrhi::IDevice* device, uint32_t samples)
    : device_(device), samples_(samples) {
  using Item = nvrhi::BindingLayoutItem;
  const Item push = Item::PushConstants(0, sizeof(OcclusionPush));
  const uint32_t first = samples > 1 ? 5 : 3;
  nvrhi::BindingLayoutDesc copy;
  copy.setVisibility(nvrhi::ShaderType::Compute)
      .addItem(push)
      .addItem(Item::Texture_SRV(first))
      .addItem(Item::Texture_SRV(first + 1))
      .addItem(Item::Texture_UAV(1))
      .addItem(Item::Texture_UAV(2));
  copy_layout_ = device_->createBindingLayout(copy);
  nvrhi::BindingLayoutDesc find;
  find.setVisibility(nvrhi::ShaderType::Compute)
      .addItem(push)
      .addItem(Item::Texture_SRV(0))
      .addItem(Item::Texture_SRV(1))
      .addItem(Item::Texture_UAV(0));
  find_layout_ = device_->createBindingLayout(find);
  nvrhi::BindingLayoutDesc blur = find;
  blur.addItem(Item::Texture_SRV(2));
  blur_layout_ = device_->createBindingLayout(blur);

  copy_pipeline_ = CreatePipeline(
      device_, copy_layout_,
      samples > 1
          ? std::span<const uint32_t>(shaders::kOcclusionCopyMultisampledCs)
          : std::span<const uint32_t>(shaders::kOcclusionCopyCs));
  find_pipeline_ = CreatePipeline(device_, find_layout_, shaders::kOcclusionCs);
  blur_pipeline_ =
      CreatePipeline(device_, blur_layout_, shaders::kOcclusionBlurCs);
}

bool OcclusionPass::is_usable() const {
  return copy_pipeline_ && find_pipeline_ && blur_pipeline_;
}

bool OcclusionPass::IsNeeded(const Environment& environment) {
  // Not true for numbers that are not finite either.
  return environment.occlusion && environment.intensity > 0 &&
         environment.occlusion_radius > 0 &&
         std::isfinite(environment.occlusion_radius) &&
         environment.occlusion_strength > 0;
}

uint32_t OcclusionPass::Scale(const Environment& environment) {
  return environment.occlusion_full_resolution ? 1 : 2;
}

OcclusionPass::Maps OcclusionPass::PrepareMaps(uint32_t width, uint32_t height,
                                               const Environment& environment) {
  if (IsNeeded(environment)) {
    const uint32_t scale = Scale(environment);
    CreateMaps((width + scale - 1) / scale, (height + scale - 1) / scale);
  } else if (!occlusion_) {
    CreateMaps(1, 1);
  }
  return {.occlusion = occlusion_, .depth = depth_};
}

void OcclusionPass::CreateMaps(uint32_t width, uint32_t height) {
  if (occlusion_ && occlusion_->getDesc().width == width &&
      occlusion_->getDesc().height == height) {
    return;
  }
  const auto create = [&](Format format, const char* name) {
    return device_->createTexture(
        nvrhi::TextureDesc()
            .setWidth(width)
            .setHeight(height)
            .setFormat(format)
            .setIsUAV(true)
            .setDebugName(name)
            .enableAutomaticStateTracking(
                nvrhi::ResourceStates::ShaderResource));
  };
  depth_ = create(Format::R32_FLOAT, "Occlusion depth");
  normals_ = create(Format::RG16_SNORM, "Occlusion normals");
  noisy_ = create(Format::R8_UNORM, "Noisy occlusion");
  occlusion_ = create(Format::R8_UNORM, "Occlusion");

  using Item = nvrhi::BindingSetItem;
  const Item push = Item::PushConstants(0, sizeof(OcclusionPush));
  nvrhi::BindingSetDesc find;
  find.addItem(push)
      .addItem(Item::Texture_SRV(0, depth_))
      .addItem(Item::Texture_SRV(1, normals_))
      .addItem(Item::Texture_UAV(0, noisy_));
  find_bindings_ = device_->createBindingSet(find, find_layout_);
  nvrhi::BindingSetDesc blur;
  blur.addItem(push)
      .addItem(Item::Texture_SRV(0, depth_))
      .addItem(Item::Texture_SRV(1, normals_))
      .addItem(Item::Texture_UAV(0, occlusion_))
      .addItem(Item::Texture_SRV(2, noisy_));
  blur_bindings_ = device_->createBindingSet(blur, blur_layout_);
  copy_bindings_ = nullptr;
}

void OcclusionPass::UpdateBindings(nvrhi::ITexture* depth,
                                   nvrhi::ITexture* normals) {
  if (copy_bindings_ && bound_depth_ == depth && bound_normals_ == normals) {
    return;
  }
  bound_depth_ = depth;
  bound_normals_ = normals;
  using Item = nvrhi::BindingSetItem;
  const uint32_t first = samples_ > 1 ? 5 : 3;
  nvrhi::BindingSetDesc desc;
  desc.addItem(Item::PushConstants(0, sizeof(OcclusionPush)))
      .addItem(Item::Texture_SRV(first, depth))
      .addItem(Item::Texture_SRV(first + 1, normals))
      .addItem(Item::Texture_UAV(1, depth_))
      .addItem(Item::Texture_UAV(2, normals_));
  copy_bindings_ = device_->createBindingSet(desc, copy_layout_);
}

void OcclusionPass::Draw(nvrhi::ICommandList* commands, nvrhi::ITexture* depth,
                         nvrhi::ITexture* normals, const Mat4& clip_from_view,
                         const Environment& environment) {
  UpdateBindings(depth, normals);
  const uint32_t scale = Scale(environment);
  const auto width = static_cast<float>(depth->getDesc().width);
  const auto height = static_cast<float>(depth->getDesc().height);
  const nvrhi::TextureDesc& size = occlusion_->getDesc();
  const Mat4 view_from_clip = glm::inverse(clip_from_view);
  const float texels = height / static_cast<float>(scale);
  const OcclusionPush push = {
      .view_from_depth = Vec4(view_from_clip[2][2], view_from_clip[3][2],
                              view_from_clip[2][3], view_from_clip[3][3]),
      .view_scale = Vec2(view_from_clip[0][0], view_from_clip[1][1]),
      .pixel_size = Vec2(2 / width, 2 / height),
      .size = {size.width, size.height},
      .sample_offset = FirstSampleOffset(samples_),
      .scale = scale,
      .is_orthographic = clip_from_view[3][3] != 0 ? 1u : 0u,
      .radius = environment.occlusion_radius,
      .strength = std::min(environment.occlusion_strength, 1.0f),
      .texels_per_meter = clip_from_view[1][1] * texels / 2,
      .max_radius = kMaxReach * texels,
      .unused = {}};

  commands->beginMarker("Occlusion");
  const auto dispatch = [&](nvrhi::IComputePipeline* pipeline,
                            nvrhi::IBindingSet* bindings) {
    commands->setComputeState(
        nvrhi::ComputeState().setPipeline(pipeline).addBindingSet(bindings));
    commands->setPushConstants(&push, sizeof(push));
    commands->dispatch((size.width + 7) / 8, (size.height + 7) / 8);
  };
  dispatch(copy_pipeline_, copy_bindings_);
  dispatch(find_pipeline_, find_bindings_);
  dispatch(blur_pipeline_, blur_bindings_);
  commands->endMarker();
}

}  // namespace moengine
