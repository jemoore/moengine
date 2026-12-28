// Owns the Vulkan device, NVRHI on top of it, and presentation to a window.
//
// Internal to the renderer: NVRHI and Vulkan types must not leave this module.

#ifndef MOENGINE_RENDERER_SRC_GRAPHICS_DEVICE_H_
#define MOENGINE_RENDERER_SRC_GRAPHICS_DEVICE_H_

#include <nvrhi/nvrhi.h>

#include <memory>
#include <string>

#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/platform/window.h"

namespace moengine {

class GraphicsDevice {
 public:
  struct Options {
    // Receives messages. Must outlive the device.
    Logger* logger = nullptr;
    // The window to present to, or null to render offscreen only. Must outlive
    // the device.
    Window* window = nullptr;
    // Path of the Vulkan library, or empty for the system's.
    std::string vulkan_library;
    // Checks how NVRHI is used, and enables the Khronos validation layer if
    // it is installed.
    bool enable_validation = false;
    bool vsync = true;
  };

  // kUnavailable if the machine has no suitable GPU or driver.
  static StatusOr<std::unique_ptr<GraphicsDevice>> Create(
      const Options& options);
  // Waits for the GPU. Release all NVRHI resources before this.
  ~GraphicsDevice();
  GraphicsDevice(const GraphicsDevice&) = delete;
  GraphicsDevice& operator=(const GraphicsDevice&) = delete;

  nvrhi::IDevice* nvrhi() const;
  const std::string& adapter_name() const;
  // True for drivers that render on the CPU.
  bool is_software() const;

  // Warnings and errors from NVRHI, the driver and validation layers so far.
  int problem_count() const;

  // Starts a frame, waiting if the GPU is two frames behind. Returns the
  // framebuffer to draw to, or null if nothing can be shown at the moment, for
  // example while minimized. If null, do not call EndFrame.
  // Requires a window.
  StatusOr<nvrhi::IFramebuffer*> BeginFrame();
  // Presents what the submitted command lists drew.
  Status EndFrame();

  // Loads the Vulkan library and returns its vkGetInstanceProcAddr, for
  // Window::Options. The library stays loaded until the program ends.
  static StatusOr<void*> LoadVulkan(const std::string& library);

 private:
  class Impl;
  explicit GraphicsDevice(std::unique_ptr<Impl> impl);

  const std::unique_ptr<Impl> impl_;
};

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_GRAPHICS_DEVICE_H_
