// The passes that draw a scene.

#ifndef MOENGINE_RENDERER_SRC_SCENE_RENDERER_H_
#define MOENGINE_RENDERER_SRC_SCENE_RENDERER_H_

#include <nvrhi/nvrhi.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "draw_list.h"
#include "gpu_assets.h"
#include "gpu_timers.h"
#include "light_clusters.h"
#include "line_pass.h"
#include "local_shadows.h"
#include "moengine/core/log.h"
#include "moengine/renderer/render_scene.h"
#include "occlusion_pass.h"
#include "scene_data.h"
#include "shadow_cascades.h"
#include "shadow_pass.h"

namespace moengine {

inline constexpr size_t kMaxDirectionalLights = 4;
inline constexpr size_t kMaxLocalLights = 256;

class SceneRenderer {
 public:
  // `samples` per pixel is 1 or 4. The references must outlive this.
  SceneRenderer(nvrhi::IDevice* device, GpuAssets& assets, GpuTimers& timers,
                Logger& logger, uint32_t samples);

  // False if the driver refused something. Then do not call Draw.
  bool is_usable() const;

  // Records everything needed to draw `scene`, which must have a camera, to
  // `target`, whose format must be sRGB.
  void Draw(nvrhi::ICommandList* commands, const RenderScene& scene,
            nvrhi::IFramebuffer* target);

  // Finds the object at a pixel of the picture that Draw makes with this size.
  // The result has one pixel, whose four bytes are the index in
  // RenderScene::objects plus 1, lowest first, or 0 for none. Null if there is
  // not enough memory.
  nvrhi::ITexture* DrawObjectId(nvrhi::ICommandList* commands,
                                const RenderScene& scene, uint32_t width,
                                uint32_t height, uint32_t x, uint32_t y);

 private:
  struct SunShadows {
    size_t light = 0;  // In RenderScene::directional_lights.
    ShadowCascades cascades;
  };
  static std::optional<SunShadows> FitSunShadows(const RenderScene& scene,
                                                 float aspect);

  void CreateScenePipelines();
  void CreateObjectIdPipelines();
  void PrepareTargets(const nvrhi::FramebufferInfoEx& info);
  void WriteFrame(nvrhi::ICommandList* commands, const RenderScene& scene,
                  const GpuEnvironment& environment,
                  const nvrhi::FramebufferInfoEx& target, const DrawView& view,
                  const Camera& camera,
                  const std::optional<SunShadows>& shadows,
                  uint32_t cluster_words);
  // Warns once if there are too many, or too many with shadows.
  void ReportLights(const RenderScene& scene, const LocalShadows& shadows);
  // Changes the lists to refer to places in SceneBuffers::instance_ids.
  void WriteInstances(nvrhi::ICommandList* commands, const RenderScene& scene,
                      std::span<DrawList* const> lists);
  // `shadows` says how many lights there are.
  void WriteLights(nvrhi::ICommandList* commands, const RenderScene& scene,
                   const LocalShadows& shadows, const LightClusters& clusters);
  void WriteShadowViews(nvrhi::ICommandList* commands,
                        const std::optional<SunShadows>& sun_shadows,
                        const LocalShadows& local_shadows);
  void UpdateBindings(const GpuEnvironment& environment,
                      const ShadowPass::Maps& shadow_maps,
                      const OcclusionPass::Maps& occlusion_maps);
  void DrawDepth(nvrhi::ICommandList* commands, const DrawList& list);
  void DrawColor(nvrhi::ICommandList* commands, const DrawList& list,
                 bool sky_visible);
  void DrawTonemapped(nvrhi::ICommandList* commands,
                      nvrhi::IFramebuffer* target, Tonemapper tonemapper);
  void DrawBatches(nvrhi::ICommandList* commands,
                   nvrhi::IFramebuffer* framebuffer,
                   std::span<const nvrhi::GraphicsPipelineHandle> pipelines,
                   std::span<const DrawBatch> batches);

  static size_t PipelineIndex(AlphaMode alpha_mode, bool double_sided,
                              bool mirrored);

  nvrhi::IDevice* const device_;
  GpuAssets& assets_;
  GpuTimers& timers_;
  Logger& logger_;
  const uint32_t samples_;
  bool reported_lights_ = false;
  bool reported_shadows_ = false;

  ShadowPass shadow_pass_;
  OcclusionPass occlusion_pass_;
  LinePass line_pass_;
  SceneBuffers buffers_;
  nvrhi::BufferHandle local_lights_;
  nvrhi::BufferHandle light_masks_;
  nvrhi::TextureHandle brdf_table_;
  nvrhi::SamplerHandle linear_sampler_;
  nvrhi::SamplerHandle shadow_sampler_;
  nvrhi::BindingLayoutHandle frame_layout_;
  nvrhi::BindingSetHandle frame_bindings_;
  // What frame_bindings_ was made for.
  std::array<nvrhi::ResourceHandle, 11> bound_;

  // By PipelineIndex. The first ones write only depth and normals.
  std::array<nvrhi::GraphicsPipelineHandle, 8> depth_pipelines_;
  std::array<nvrhi::GraphicsPipelineHandle, 12> scene_pipelines_;
  nvrhi::GraphicsPipelineHandle sky_pipeline_;
  std::array<nvrhi::GraphicsPipelineHandle, 12> object_id_pipelines_;
  nvrhi::TextureHandle object_id_;
  nvrhi::FramebufferHandle object_id_framebuffer_;

  nvrhi::ShaderHandle tonemap_vertex_shader_;
  nvrhi::ShaderHandle tonemap_pixel_shader_;
  nvrhi::BindingLayoutHandle tonemap_layout_;
  nvrhi::GraphicsPipelineHandle tonemap_pipeline_;
  nvrhi::Format tonemap_format_ = nvrhi::Format::UNKNOWN;

  // For the current size.
  nvrhi::TextureHandle color_;
  nvrhi::TextureHandle depth_;
  nvrhi::TextureHandle normals_;
  nvrhi::TextureHandle resolved_;  // The same as color_ with one sample.
  nvrhi::FramebufferHandle depth_framebuffer_;
  nvrhi::FramebufferHandle framebuffer_;
  nvrhi::BindingSetHandle tonemap_bindings_;
};

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_SCENE_RENDERER_H_
