// The application window.

#ifndef MOENGINE_PLATFORM_WINDOW_H_
#define MOENGINE_PLATFORM_WINDOW_H_

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/platform/input_types.h"

struct GLFWcursor;
struct GLFWwindow;

namespace moengine {

class GamepadReader;

struct WindowSize {
  int width = 0;
  int height = 0;
  friend bool operator==(const WindowSize&, const WindowSize&) = default;
};

enum class CursorShape : uint8_t {
  kArrow,
  kText,
  kHand,
  kResizeAll,
  kResizeHorizontal,
  kResizeVertical,
  kResizeDiagonalDown,  // From the top left to the bottom right.
  kResizeDiagonalUp,
  kNotAllowed,
};

struct WindowIcon {
  int size = 0;  // Width and height.
  // Red, green, blue and alpha of each pixel, row by row from the top.
  std::string_view pixels;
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

  // What the player did since the last call, for Input::Handle. Gamepads are
  // read now, and only if this window has the focus.
  std::vector<InputEvent> TakeInput();

  // Hides the mouse pointer and lets it move without limit, for looking around.
  void SetCursorLocked(bool locked);

  // Some shapes do not exist everywhere, and leave the arrow.
  void SetCursorShape(CursorShape shape);

  // Text is UTF-8. Empty if the clipboard has none.
  std::string ClipboardText() const;
  void SetClipboardText(const std::string& text);

  // Files and directories that the user dropped on the window since the last
  // call.
  std::vector<std::filesystem::path> TakeDroppedFiles();

  void SetTitle(const std::string& title);

  // Square pictures of different sizes, of which the system chooses. Does
  // nothing on macOS, where the app has the icon, and on some Linux desktops.
  void SetIcon(std::span<const WindowIcon> icons);

  // Whether the user wants to close it. It stays open until it is destroyed.
  bool ShouldClose() const;
  // Forgets that until the user tries again.
  void KeepOpen();

  // Size in pixels. Zero while minimized on some platforms.
  WindowSize FramebufferSize() const;
  bool IsMinimized() const;
  bool IsFocused() const;
  // How many pixels something should have that has one pixel on an ordinary
  // display, such as 2 on a Retina display.
  float ContentScale() const;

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
  // The functions that GLFW calls.
  struct Callbacks;

  explicit Window(GLFWwindow* window);

  GLFWwindow* const window_;
  std::vector<InputEvent> events_;
  std::vector<std::filesystem::path> dropped_files_;
  CursorShape cursor_shape_ = CursorShape::kArrow;
  // By shape, created when first needed.
  std::array<GLFWcursor*, 9> cursors_ = {};
  const std::unique_ptr<GamepadReader> gamepads_;
  // In screen coordinates. Nothing if the next position is not comparable.
  std::optional<Vec2> last_cursor_;
  WindowSize windowed_size_;  // To go back to after full screen.
  int windowed_x_ = 0;
  int windowed_y_ = 0;
};

}  // namespace moengine

#endif  // MOENGINE_PLATFORM_WINDOW_H_
