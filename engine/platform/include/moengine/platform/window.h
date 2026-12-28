// The application window.

#ifndef MOENGINE_PLATFORM_WINDOW_H_
#define MOENGINE_PLATFORM_WINDOW_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "moengine/core/status.h"

struct GLFWwindow;

namespace moengine {

struct WindowSize {
  int width = 0;
  int height = 0;
  friend bool operator==(const WindowSize&, const WindowSize&) = default;
};

// All methods must be called on the main thread.
class Window {
 public:
  struct Options {
    std::string title = "moengine";
    WindowSize size = {1280, 720};
    // The Vulkan library's vkGetInstanceProcAddr, or null for the system's.
    // The first window decides this for the whole process.
    void* vulkan_get_instance_proc_addr = nullptr;
  };

  // kUnavailable if there is no display or no Vulkan support.
  static StatusOr<std::unique_ptr<Window>> Create(const Options& options);
  ~Window();
  Window(const Window&) = delete;
  Window& operator=(const Window&) = delete;

  // Handles pending events of every window.
  static void PollEvents();

  bool ShouldClose() const;

  // Size in pixels. Zero while minimized on some platforms.
  WindowSize FramebufferSize() const;
  bool IsMinimized() const;

  // Size in screen coordinates, which differ from pixels on scaled displays.
  void Resize(WindowSize size);
  void Minimize();
  void Restore();
  void SetFullscreen(bool fullscreen);

  // Vulkan instance extensions needed by CreateVulkanSurface.
  static std::vector<const char*> RequiredVulkanExtensions();

  // Takes a VkInstance and returns a VkSurfaceKHR, which the caller owns.
  StatusOr<uint64_t> CreateVulkanSurface(void* vulkan_instance);

 private:
  explicit Window(GLFWwindow* window) : window_(window) {}

  GLFWwindow* const window_;
  WindowSize windowed_size_;  // To go back to after full screen.
  int windowed_x_ = 0;
  int windowed_y_ = 0;
};

}  // namespace moengine

#endif  // MOENGINE_PLATFORM_WINDOW_H_
