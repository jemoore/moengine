#include "moengine/platform/window.h"

#include <vulkan/vulkan.h>
// GLFW declares its Vulkan functions only if Vulkan comes first.
#include <GLFW/glfw3.h>

#include <bit>
#include <format>
#include <utility>

#include "glfw_input.h"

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

struct Window::Callbacks {
  static Window& Of(GLFWwindow* window) {
    return *static_cast<Window*>(glfwGetWindowUserPointer(window));
  }

  static void Key(GLFWwindow* window, int key, int /*scancode*/, int action,
                  int /*modifiers*/) {
    if (action == GLFW_REPEAT) return;
    AddButton(window, ButtonFromGlfwKey(key), action);
  }
  static void MouseButton(GLFWwindow* window, int button, int action,
                          int /*modifiers*/) {
    AddButton(window, ButtonFromGlfwMouseButton(button), action);
  }
  static void AddButton(GLFWwindow* window, std::optional<Button> button,
                        int action) {
    if (!button) return;
    Of(window).events_.emplace_back(
        ButtonEvent{.button = *button, .down = action == GLFW_PRESS});
  }

  static void Cursor(GLFWwindow* window, double x, double y) {
    Window& self = Of(window);
    const Vec2 cursor(static_cast<float>(x), static_cast<float>(y));
    const Vec2 delta = cursor - self.last_cursor_.value_or(cursor);
    self.last_cursor_ = cursor;
    // Screen coordinates differ from pixels on scaled displays.
    WindowSize size;
    glfwGetWindowSize(window, &size.width, &size.height);
    if (size.width <= 0 || size.height <= 0) return;
    const WindowSize pixels = self.FramebufferSize();
    const Vec2 scale(
        static_cast<float>(pixels.width) / static_cast<float>(size.width),
        static_cast<float>(pixels.height) / static_cast<float>(size.height));
    self.events_.emplace_back(
        MouseMoveEvent{.position = cursor * scale, .delta = delta * scale});
  }

  static void Scroll(GLFWwindow* window, double x, double y) {
    Of(window).events_.emplace_back(ScrollEvent{
        .delta = Vec2(static_cast<float>(x), static_cast<float>(y))});
  }

  static void Focus(GLFWwindow* window, int focused) {
    Window& self = Of(window);
    self.last_cursor_.reset();
    if (focused == GLFW_TRUE) return;
    self.gamepads_->Reset();
    self.events_.emplace_back(FocusLostEvent());
  }
};

Window::Window(GLFWwindow* window)
    : window_(window), gamepads_(std::make_unique<GamepadReader>()) {
  glfwSetWindowUserPointer(window_, this);
  glfwSetKeyCallback(window_, &Callbacks::Key);
  glfwSetMouseButtonCallback(window_, &Callbacks::MouseButton);
  glfwSetCursorPosCallback(window_, &Callbacks::Cursor);
  glfwSetScrollCallback(window_, &Callbacks::Scroll);
  glfwSetWindowFocusCallback(window_, &Callbacks::Focus);
}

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

std::vector<InputEvent> Window::TakeInput() {
  if (glfwGetWindowAttrib(window_, GLFW_FOCUSED) == GLFW_TRUE) {
    std::vector<GLFWgamepadstate> gamepads;
    for (int id = GLFW_JOYSTICK_1; id <= GLFW_JOYSTICK_LAST; ++id) {
      GLFWgamepadstate state;
      if (glfwGetGamepadState(id, &state) == GLFW_TRUE) {
        gamepads.push_back(state);
      }
    }
    gamepads_->Update(gamepads, events_);
  }
  return std::exchange(events_, {});
}

void Window::SetCursorLocked(bool locked) {
  glfwSetInputMode(window_, GLFW_CURSOR,
                   locked ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
  if (glfwRawMouseMotionSupported() == GLFW_TRUE) {
    glfwSetInputMode(window_, GLFW_RAW_MOUSE_MOTION,
                     locked ? GLFW_TRUE : GLFW_FALSE);
  }
  last_cursor_.reset();
}

void Window::SetTitle(const std::string& title) {
  glfwSetWindowTitle(window_, title.c_str());
}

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
