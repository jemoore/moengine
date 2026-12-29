#include "moengine/renderer/renderer.h"

#include <cstddef>
#include <cstring>
#include <exception>
#include <format>
#include <utility>

#include "gpu_assets.h"
#include "gpu_timers.h"
#include "graphics_device.h"
#include "moengine/core/check.h"
#include "overlay_pass.h"
#include "scene_renderer.h"

namespace moengine {
namespace {

// NVRHI and the Vulkan headers throw if memory or the device is lost.
template <typename Function>
auto CatchAll(Function&& function) -> decltype(function()) {
  try {
    return std::forward<Function>(function)();
  } catch (const std::exception& e) {
    return Status(StatusCode::kInternal,
                  std::format("the graphics driver failed: {}", e.what()));
  }
}

}  // namespace

class Renderer::Impl {
 public:
  Impl(std::unique_ptr<GraphicsDevice> graphics, const Options& options)
      : graphics_(std::move(graphics)),
        logger_(*options.logger),
        assets_(graphics_->nvrhi(), options.load_asset, options.jobs, logger_),
        timers_(graphics_->nvrhi()),
        scene_renderer_(graphics_->nvrhi(), assets_, timers_, logger_,
                        options.antialiasing ? 4 : 1),
        overlay_pass_(graphics_->nvrhi(), assets_),
        commands_(graphics_->nvrhi()->createCommandList()) {}

  Status Render(const RenderScene& scene) {
    MO_ASSIGN_OR_RETURN(nvrhi::IFramebuffer* const target,
                        graphics_->BeginFrame());
    if (!target) return OkStatus();
    StartRecording(GpuAssets::Mode::kPoll);
    if (scene.camera) {
      scene_renderer_.Draw(commands_, scene, target);
    } else {
      commands_->clearTextureFloat(
          target->getDesc().colorAttachments[0].texture, nvrhi::AllSubresources,
          nvrhi::Color(0.2f, 0, 0.2f, 1));
      if (!reported_camera_) {
        logger_.Warning("renderer", "The scene has no camera");
      }
    }
    reported_camera_ = !scene.camera;
    DrawOverlay(scene.overlay, target);
    commands_->close();
    is_recording_ = false;
    graphics_->nvrhi()->executeCommandList(commands_);
    timers_.EndFrame();
    return graphics_->EndFrame();
  }

  StatusOr<RenderedImage> RenderImage(const RenderScene& scene, uint32_t width,
                                      uint32_t height) {
    nvrhi::IDevice* const device = graphics_->nvrhi();
    const auto desc =
        nvrhi::TextureDesc()
            .setWidth(width)
            .setHeight(height)
            .setFormat(nvrhi::Format::SRGBA8_UNORM)
            .setIsRenderTarget(true)
            .setDebugName("Image")
            .enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget);
    const nvrhi::TextureHandle target = device->createTexture(desc);
    const nvrhi::StagingTextureHandle staging =
        device->createStagingTexture(desc, nvrhi::CpuAccessMode::Read);
    if (!target || !staging) {
      return Status(StatusCode::kResourceExhausted,
                    "not enough GPU memory for the image");
    }
    const nvrhi::FramebufferHandle framebuffer = device->createFramebuffer(
        nvrhi::FramebufferDesc().addColorAttachment(target));
    StartRecording(GpuAssets::Mode::kWait);
    scene_renderer_.Draw(commands_, scene, framebuffer);
    DrawOverlay(scene.overlay, framebuffer);
    commands_->copyTexture(staging, {}, target, {});
    commands_->close();
    is_recording_ = false;
    device->executeCommandList(commands_);
    timers_.EndFrame();
    if (!device->waitForIdle()) {
      return Status(StatusCode::kUnavailable, "the GPU was lost");
    }
    timers_.Collect();

    size_t pitch = 0;
    const void* const data = device->mapStagingTexture(
        staging, {}, nvrhi::CpuAccessMode::Read, &pitch);
    if (!data) {
      return Status(StatusCode::kInternal, "cannot read the image");
    }
    RenderedImage image{.width = width, .height = height, .pixels = {}};
    image.pixels.resize(size_t{width} * height);
    for (size_t y = 0; y < height; ++y) {
      std::memcpy(&image.pixels[y * width],
                  static_cast<const std::byte*>(data) + y * pitch,
                  size_t{width} * sizeof(image.pixels[0]));
    }
    device->unmapStagingTexture(staging);
    device->runGarbageCollection();
    return image;
  }

  Status Preload(const RenderScene& scene) {
    StartRecording(GpuAssets::Mode::kPoll);
    assets_.Preload(commands_, scene);
    commands_->close();
    is_recording_ = false;
    graphics_->nvrhi()->executeCommandList(commands_);
    timers_.EndFrame();
    return OkStatus();
  }

  bool is_usable() const {
    return scene_renderer_.is_usable() && overlay_pass_.is_usable();
  }
  GpuAssets& assets() { return assets_; }
  const GpuAssets& assets() const { return assets_; }
  const GpuTimers& timers() const { return timers_; }
  int problem_count() const { return graphics_->problem_count(); }

 private:
  void DrawOverlay(const RenderOverlay& overlay, nvrhi::IFramebuffer* target) {
    if (overlay.quads.empty()) return;
    timers_.Measure(commands_, "Overlay",
                    [&] { overlay_pass_.Draw(commands_, overlay, target); });
  }

  void StartRecording(GpuAssets::Mode mode) {
    // If the driver threw during the last frame, that list cannot be used.
    if (is_recording_) commands_ = graphics_->nvrhi()->createCommandList();
    commands_->open();
    is_recording_ = true;
    timers_.BeginFrame();
    assets_.Begin(commands_, mode);
  }

  // First, because it has to be destroyed last.
  const std::unique_ptr<GraphicsDevice> graphics_;
  Logger& logger_;
  GpuAssets assets_;
  GpuTimers timers_;
  SceneRenderer scene_renderer_;
  OverlayPass overlay_pass_;
  nvrhi::CommandListHandle commands_;
  bool is_recording_ = false;
  bool reported_camera_ = false;
};

StatusOr<std::unique_ptr<Renderer>> Renderer::Create(Options options) {
  MO_CHECK(options.logger && options.load_asset, "options are missing");
  MO_ASSIGN_OR_RETURN(
      std::unique_ptr<GraphicsDevice> graphics,
      GraphicsDevice::Create({.logger = options.logger,
                              .window = options.window,
                              .vulkan_library = options.vulkan_library,
                              .enable_validation = options.enable_validation,
                              .vsync = options.vsync}));
  return CatchAll([&]() -> StatusOr<std::unique_ptr<Renderer>> {
    auto impl = std::make_unique<Impl>(std::move(graphics), options);
    if (!impl->is_usable()) {
      return Status(StatusCode::kInternal,
                    "the graphics driver refused a shader or pipeline");
    }
    return std::unique_ptr<Renderer>(new Renderer(std::move(impl)));
  });
}

Renderer::Renderer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Renderer::~Renderer() = default;

Status Renderer::Render(const RenderScene& scene) {
  return CatchAll([&]() -> Status { return impl_->Render(scene); });
}

StatusOr<RenderedImage> Renderer::RenderImage(const RenderScene& scene,
                                              uint32_t width, uint32_t height) {
  if (width == 0 || height == 0 || width > kMaxRenderSize ||
      height > kMaxRenderSize) {
    return Status(StatusCode::kInvalidArgument,
                  std::format("the size must be from 1 to {}, not {}x{}",
                              kMaxRenderSize, width, height));
  }
  if (!scene.camera) {
    return Status(StatusCode::kFailedPrecondition, "the scene has no camera");
  }
  return CatchAll([&]() -> StatusOr<RenderedImage> {
    return impl_->RenderImage(scene, width, height);
  });
}

Status Renderer::Preload(const RenderScene& scene) {
  return CatchAll([&]() -> Status { return impl_->Preload(scene); });
}

bool Renderer::IsLoading() const {
  return std::as_const(*impl_).assets().is_loading();
}

void Renderer::ReloadAssets(std::span<const AssetId> ids) {
  impl_->assets().Reload(ids);
}

std::vector<PassTime> Renderer::PassTimes() const {
  return impl_->timers().times();
}

int Renderer::problem_count() const { return impl_->problem_count(); }

}  // namespace moengine
