#include "moengine/platform/window.h"

#include <vulkan/vulkan.h>
// GLFW declares its Vulkan functions only if Vulkan comes first.
#include <GLFW/glfw3.h>

#include <bit>
#include <format>

namespace moengine {
namespace {

// GLFW is one per process. It lives as long as any window; main thread only.
int g_window_count = 0;

Status GlfwError(std::string_view action) {
  const char* description = nullptr;
  glfwGetError(&description);
  return Status(StatusCode::kUnavailable,
                std::format("cannot {}: {}", action,
                            description ? description : "unknown error"));
}

void ReleaseGlfw() {
  if (g_window_count == 0) glfwTerminate();
}

}  // namespace

StatusOr<std::unique_ptr<Window>> Window::Create(const Options& options) {
  if (g_window_count == 0) {
    glfwInitVulkanLoader(reinterpret_cast<PFN_vkGetInstanceProcAddr>(
        options.vulkan_get_instance_proc_addr));
#ifdef __APPLE__
    // Otherwise GLFW moves the program to its app bundle's resources.
    glfwInitHint(GLFW_COCOA_CHDIR_RESOURCES, GLFW_FALSE);
#endif
    if (!glfwInit()) return GlfwError("start the window system");
  }
  if (!glfwVulkanSupported()) {
    const Status error = GlfwError("use Vulkan with the window system");
    ReleaseGlfw();
    return error;
  }
  glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
  GLFWwindow* const window =
      glfwCreateWindow(options.size.width, options.size.height,
                       options.title.c_str(), nullptr, nullptr);
  if (!window) {
    const Status error = GlfwError("create a window");
    ReleaseGlfw();
    return error;
  }
  ++g_window_count;
  return std::unique_ptr<Window>(new Window(window));
}

Window::~Window() {
  glfwDestroyWindow(window_);
  --g_window_count;
  ReleaseGlfw();
}

void Window::PollEvents() { glfwPollEvents(); }

bool Window::ShouldClose() const { return glfwWindowShouldClose(window_); }

WindowSize Window::FramebufferSize() const {
  WindowSize size;
  glfwGetFramebufferSize(window_, &size.width, &size.height);
  return size;
}

bool Window::IsMinimized() const {
  return glfwGetWindowAttrib(window_, GLFW_ICONIFIED) == GLFW_TRUE;
}

void Window::Resize(WindowSize size) {
  glfwSetWindowSize(window_, size.width, size.height);
}

void Window::Minimize() { glfwIconifyWindow(window_); }

void Window::Restore() { glfwRestoreWindow(window_); }

void Window::SetFullscreen(bool fullscreen) {
  if (fullscreen == (glfwGetWindowMonitor(window_) != nullptr)) return;
  if (!fullscreen) {
    glfwSetWindowMonitor(window_, nullptr, windowed_x_, windowed_y_,
                         windowed_size_.width, windowed_size_.height,
                         GLFW_DONT_CARE);
    return;
  }
  GLFWmonitor* const monitor = glfwGetPrimaryMonitor();
  const GLFWvidmode* const mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
  if (!mode) return;  // No display is connected.
  glfwGetWindowPos(window_, &windowed_x_, &windowed_y_);
  glfwGetWindowSize(window_, &windowed_size_.width, &windowed_size_.height);
  glfwSetWindowMonitor(window_, monitor, 0, 0, mode->width, mode->height,
                       mode->refreshRate);
}

std::vector<const char*> Window::RequiredVulkanExtensions() {
  uint32_t count = 0;
  const char** const names = glfwGetRequiredInstanceExtensions(&count);
  return names ? std::vector<const char*>(names, names + count)
               : std::vector<const char*>();
}

StatusOr<uint64_t> Window::CreateVulkanSurface(void* vulkan_instance) {
  VkSurfaceKHR surface = VK_NULL_HANDLE;
  const VkResult result = glfwCreateWindowSurface(
      static_cast<VkInstance>(vulkan_instance), window_, nullptr, &surface);
  if (result != VK_SUCCESS) return GlfwError("create a Vulkan surface");
  return std::bit_cast<uint64_t>(surface);
}

}  // namespace moengine
