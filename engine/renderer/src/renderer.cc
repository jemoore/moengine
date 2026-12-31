#include "moengine/renderer/renderer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <format>
#include <optional>
#include <utility>
#include <vector>

#include "canvas_pass.h"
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

Status CheckCamera(const RenderScene& scene) {
  if (scene.camera) return OkStatus();
  return Status(StatusCode::kFailedPrecondition, "the scene has no camera");
}

Status CheckSize(uint32_t width, uint32_t height) {
  if (width == 0 || height == 0 || width > kMaxRenderSize ||
      height > kMaxRenderSize) {
    return Status(StatusCode::kInvalidArgument,
                  std::format("the size must be from 1 to {}, not {}x{}",
                              kMaxRenderSize, width, height));
  }
  return OkStatus();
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
        canvas_pass_(graphics_->nvrhi(), assets_),
        commands_(graphics_->nvrhi()->createCommandList()) {}

  Status Render(const RenderScene& scene) {
    return RenderToWindow([&](nvrhi::IFramebuffer* target) {
      if (scene.camera) {
        scene_renderer_.Draw(commands_, scene, target);
      } else {
        Clear(target, nvrhi::Color(0.2f, 0, 0.2f, 1));
        if (!reported_camera_) {
          logger_.Warning("renderer", "The scene has no camera");
        }
      }
      reported_camera_ = !scene.camera;
      DrawOverlay(scene.overlay, target);
    });
  }

  StatusOr<RenderedImage> RenderImage(const RenderScene& scene, uint32_t width,
                                      uint32_t height) {
    return RenderToMemory(width, height, [&](nvrhi::IFramebuffer* target) {
      scene_renderer_.Draw(commands_, scene, target);
      DrawOverlay(scene.overlay, target);
    });
  }

  Status RenderCanvas(const Canvas& canvas) {
    return RenderToWindow(
        [&](nvrhi::IFramebuffer* target) { DrawCanvas(canvas, target); });
  }

  StatusOr<RenderedImage> RenderCanvasImage(const Canvas& canvas,
                                            uint32_t width, uint32_t height) {
    return RenderToMemory(width, height, [&](nvrhi::IFramebuffer* target) {
      DrawCanvas(canvas, target);
    });
  }

  StatusOr<std::optional<size_t>> FindObject(const RenderScene& scene,
                                             uint32_t width, uint32_t height,
                                             uint32_t x, uint32_t y) {
    nvrhi::IDevice* const device = graphics_->nvrhi();
    StartRecording(GpuAssets::Mode::kPoll);
    nvrhi::ITexture* const result =
        scene_renderer_.DrawObjectId(commands_, scene, width, height, x, y);
    const nvrhi::StagingTextureHandle staging =
        result ? device->createStagingTexture(result->getDesc(),
                                              nvrhi::CpuAccessMode::Read)
               : nullptr;
    if (staging) commands_->copyTexture(staging, {}, result, {});
    commands_->close();
    is_recording_ = false;
    device->executeCommandList(commands_);
    timers_.EndFrame();
    if (!staging) {
      return Status(StatusCode::kResourceExhausted, "not enough GPU memory");
    }
    if (!device->waitForIdle()) {
      return Status(StatusCode::kUnavailable, "the GPU was lost");
    }
    size_t pitch = 0;
    const void* const data = device->mapStagingTexture(
        staging, {}, nvrhi::CpuAccessMode::Read, &pitch);
    if (!data) {
      return Status(StatusCode::kInternal, "cannot read the result");
    }
    std::array<uint8_t, 4> bytes{};
    std::memcpy(bytes.data(), data, sizeof(bytes));
    const uint32_t number = bytes[0] | uint32_t{bytes[1]} << 8 |
                            uint32_t{bytes[2]} << 16 | uint32_t{bytes[3]} << 24;
    device->unmapStagingTexture(staging);
    if (number == 0) return std::optional<size_t>();
    return std::optional<size_t>(number - 1);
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
    return scene_renderer_.is_usable() && overlay_pass_.is_usable() &&
           canvas_pass_.is_usable();
  }
  GpuAssets& assets() { return assets_; }
  const GpuAssets& assets() const { return assets_; }
  const GpuTimers& timers() const { return timers_; }
  int problem_count() const { return graphics_->problem_count(); }

 private:
  // What a view of a canvas is drawn to.
  struct ViewTarget {
    nvrhi::TextureHandle texture;
    nvrhi::FramebufferHandle framebuffer;
  };

  // `draw` gets the framebuffer, and records commands.
  template <typename Function>
  Status RenderToWindow(const Function& draw) {
    MO_ASSIGN_OR_RETURN(nvrhi::IFramebuffer* const target,
                        graphics_->BeginFrame());
    if (!target) return OkStatus();
    StartRecording(GpuAssets::Mode::kPoll);
    draw(target);
    commands_->close();
    is_recording_ = false;
    graphics_->nvrhi()->executeCommandList(commands_);
    timers_.EndFrame();
    return graphics_->EndFrame();
  }

  template <typename Function>
  StatusOr<RenderedImage> RenderToMemory(uint32_t width, uint32_t height,
                                         const Function& draw) {
    nvrhi::IDevice* const device = graphics_->nvrhi();
    const ViewTarget target = CreateTarget(width, height);
    const nvrhi::StagingTextureHandle staging =
        target.texture
            ? device->createStagingTexture(target.texture->getDesc(),
                                           nvrhi::CpuAccessMode::Read)
            : nullptr;
    if (!staging) {
      return Status(StatusCode::kResourceExhausted,
                    "not enough GPU memory for the image");
    }
    StartRecording(GpuAssets::Mode::kWait);
    draw(target.framebuffer);
    commands_->copyTexture(staging, {}, target.texture, {});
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

  // Its texture is null if there is not enough memory.
  ViewTarget CreateTarget(uint32_t width, uint32_t height) {
    nvrhi::IDevice* const device = graphics_->nvrhi();
    ViewTarget result;
    result.texture = device->createTexture(
        nvrhi::TextureDesc()
            .setWidth(width)
            .setHeight(height)
            .setFormat(nvrhi::Format::SRGBA8_UNORM)
            .setIsRenderTarget(true)
            .setDebugName("Image")
            .enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget));
    if (result.texture) {
      result.framebuffer = device->createFramebuffer(
          nvrhi::FramebufferDesc().addColorAttachment(result.texture));
    }
    return result;
  }

  void Clear(nvrhi::IFramebuffer* target, const nvrhi::Color& color) {
    commands_->clearTextureFloat(target->getDesc().colorAttachments[0].texture,
                                 nvrhi::AllSubresources, color);
  }

  void DrawCanvas(const Canvas& canvas, nvrhi::IFramebuffer* target) {
    std::vector<nvrhi::TextureHandle> textures(canvas.views.size());
    views_.resize(canvas.views.size());
    for (size_t i = 0; i < canvas.views.size(); ++i) {
      const CanvasView& view = canvas.views[i];
      if (view.width == 0 || view.height == 0 || view.width > kMaxRenderSize ||
          view.height > kMaxRenderSize) {
        continue;
      }
      if (!views_[i].texture ||
          views_[i].texture->getDesc().width != view.width ||
          views_[i].texture->getDesc().height != view.height) {
        views_[i] = CreateTarget(view.width, view.height);
        if (!views_[i].texture) continue;
      }
      nvrhi::IFramebuffer* const framebuffer = views_[i].framebuffer;
      if (view.scene.camera) {
        scene_renderer_.Draw(commands_, view.scene, framebuffer);
      } else {
        Clear(framebuffer, nvrhi::Color(0, 0, 0, 1));
      }
      DrawOverlay(view.scene.overlay, framebuffer);
      textures[i] = views_[i].texture;
    }
    timers_.Measure(commands_, "Canvas", [&] {
      canvas_pass_.Draw(commands_, canvas, textures, target);
    });
  }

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
  CanvasPass canvas_pass_;
  std::vector<ViewTarget> views_;  // Of the last canvas.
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

StatusOr<void*> Renderer::LoadVulkan(const std::string& library) {
  return GraphicsDevice::LoadVulkan(library);
}

Renderer::Renderer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Renderer::~Renderer() = default;

Status Renderer::Render(const RenderScene& scene) {
  return CatchAll([&]() -> Status { return impl_->Render(scene); });
}

StatusOr<RenderedImage> Renderer::RenderImage(const RenderScene& scene,
                                              uint32_t width, uint32_t height) {
  MO_RETURN_IF_ERROR(CheckSize(width, height));
  MO_RETURN_IF_ERROR(CheckCamera(scene));
  return CatchAll([&]() -> StatusOr<RenderedImage> {
    return impl_->RenderImage(scene, width, height);
  });
}

Status Renderer::RenderCanvas(const Canvas& canvas) {
  return CatchAll([&]() -> Status { return impl_->RenderCanvas(canvas); });
}

StatusOr<RenderedImage> Renderer::RenderCanvasImage(const Canvas& canvas,
                                                    uint32_t width,
                                                    uint32_t height) {
  MO_RETURN_IF_ERROR(CheckSize(width, height));
  return CatchAll([&]() -> StatusOr<RenderedImage> {
    return impl_->RenderCanvasImage(canvas, width, height);
  });
}

StatusOr<std::optional<size_t>> Renderer::FindObject(const RenderScene& scene,
                                                     uint32_t width,
                                                     uint32_t height,
                                                     uint32_t x, uint32_t y) {
  MO_RETURN_IF_ERROR(CheckSize(width, height));
  MO_RETURN_IF_ERROR(CheckCamera(scene));
  if (x >= width || y >= height) return std::optional<size_t>();
  return CatchAll([&]() -> StatusOr<std::optional<size_t>> {
    return impl_->FindObject(scene, width, height, x, y);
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
