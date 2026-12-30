// Draws scenes, to a window or into memory.

#ifndef MOENGINE_RENDERER_RENDERER_H_
#define MOENGINE_RENDERER_RENDERER_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "moengine/core/job_system.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/platform/window.h"
#include "moengine/reflect/references.h"
#include "moengine/renderer/canvas.h"
#include "moengine/renderer/render_scene.h"

namespace moengine {

struct RenderedImage {
  uint32_t width = 0;
  uint32_t height = 0;
  // Rows from top to bottom: red, green, blue as sRGB, and 255.
  std::vector<std::array<uint8_t, 4>> pixels;
};

// How long the GPU worked on one step of a frame.
struct PassTime {
  std::string name;
  float milliseconds = 0;
};

// Not thread-safe.
class Renderer {
 public:
  // Returns the cooked file of an asset. With Options::jobs, this is called
  // from several threads at the same time.
  using AssetLoader = std::function<StatusOr<std::string>(const AssetId&)>;

  struct Options {
    // Receives messages. Must outlive the renderer.
    Logger* logger = nullptr;
    AssetLoader load_asset;
    // Where assets are loaded, so that drawing goes on meanwhile. Must outlive
    // the renderer. Null to load each one while drawing the frame that needs it
    // first.
    JobSystem* jobs = nullptr;
    // The window to present to, or null. Must outlive the renderer.
    Window* window = nullptr;
    // Path of the Vulkan library, or empty for the system's.
    std::string vulkan_library;
    // Smooth edges with four samples per pixel instead of one.
    bool antialiasing = true;
    bool vsync = true;
    // Finds mistakes in the renderer. Slow.
    bool enable_validation = false;
  };

  // kUnavailable if the machine has no suitable GPU or driver.
  static StatusOr<std::unique_ptr<Renderer>> Create(Options options);
  // What Window::Options::vulkan_get_instance_proc_addr has to be for a window
  // to use the library that Options::vulkan_library names.
  static StatusOr<void*> LoadVulkan(const std::string& library);
  ~Renderer();
  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;

  // Draws to the window and presents it. Requires a window. Does nothing while
  // it is minimized.
  //
  // Assets are loaded when they are first seen. Until then, meshes are left
  // out, materials are gray, and the environment stays as it was. What cannot
  // be loaded is reported once and replaced by something magenta.
  Status Render(const RenderScene& scene);

  // Draws into memory, and waits for all assets and the result. Fails if the
  // scene has no camera. Sizes are from 1 to kMaxRenderSize.
  StatusOr<RenderedImage> RenderImage(const RenderScene& scene, uint32_t width,
                                      uint32_t height);

  // The same for a canvas and its views. Assets are loaded as for Render.
  Status RenderCanvas(const Canvas& canvas);
  // The same as RenderImage. Views may have no camera.
  StatusOr<RenderedImage> RenderCanvasImage(const Canvas& canvas,
                                            uint32_t width, uint32_t height);

  // Which of RenderScene::objects is seen at a pixel of the picture that the
  // scene gives with this size, or nothing. Assets are used if they are loaded.
  // Waits for the GPU. Fails if the scene has no camera.
  StatusOr<std::optional<size_t>> FindObject(const RenderScene& scene,
                                             uint32_t width, uint32_t height,
                                             uint32_t x, uint32_t y);

  // Loads all assets of the objects and the environment, and waits for them.
  // Call it before showing a level.
  Status Preload(const RenderScene& scene);

  // Whether anything in the last frame was not loaded yet.
  bool IsLoading() const;

  // Loads these assets again when they are next used, because they changed. The
  // previous versions are drawn until then.
  void ReloadAssets(std::span<const AssetId> ids);

  // For each step of a frame, in order: the last image, or with a window one of
  // the last few frames. Empty before that.
  // All times are 0 if the GPU cannot measure them, such as in a virtual Mac.
  std::vector<PassTime> PassTimes() const;

  // Warnings and errors from the graphics driver so far.
  int problem_count() const;

 private:
  class Impl;
  explicit Renderer(std::unique_ptr<Impl> impl);

  const std::unique_ptr<Impl> impl_;
};

}  // namespace moengine

#endif  // MOENGINE_RENDERER_RENDERER_H_
