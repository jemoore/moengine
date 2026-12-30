// The contents of the editor's window.

#ifndef MOENGINE_EDITOR_UI_EDITOR_UI_H_
#define MOENGINE_EDITOR_UI_EDITOR_UI_H_

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "moengine/core/json.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/editor/editor.h"
#include "moengine/editor/log_history.h"
#include "moengine/platform/input_types.h"
#include "moengine/platform/window.h"
#include "moengine/renderer/canvas.h"
#include "moengine/renderer/render_scene.h"

namespace moengine {

// Shows the state of an Editor, and changes it only through commands. Needs
// neither a window nor a GPU. Main thread only.
class EditorUi {
 public:
  struct Options {
    // Both must outlive this.
    const Editor* editor = nullptr;
    const LogHistory* log = nullptr;
    // Runs a command of `editor`.
    std::function<StatusOr<Json>(std::string_view command,
                                 const Json& parameters)>
        run;
    // Renderer::FindObject of the renderer that draws the canvas. Without it,
    // clicking in the 3D view selects nothing.
    std::function<StatusOr<std::optional<size_t>>(
        const RenderScene& scene, uint32_t width, uint32_t height, uint32_t x,
        uint32_t y)>
        find_object;
    // Editor::SendInput. Without it, nobody can play in the window.
    std::function<void(const InputEvent&)> send_input;
    // Those of the window. May be missing.
    std::function<std::string()> get_clipboard;
    std::function<void(const std::string&)> set_clipboard;
  };

  struct Frame {
    Vec2 size = Vec2(0);  // In pixels.
    float scale = 1;      // See Window::ContentScale.
    float seconds = 0;    // Since the last frame.
    // Whether the window is in front. When it comes back, changed files are
    // imported.
    bool is_focused = true;
  };

  explicit EditorUi(Options options);
  ~EditorUi();
  EditorUi(const EditorUi&) = delete;
  EditorUi& operator=(const EditorUi&) = delete;

  void Handle(const InputEvent& event);
  // The user has dropped this on the window: the directory of a project to
  // open, or a file to import.
  void Drop(const std::filesystem::path& path);
  // Call this when the user closes the window. If changes would be lost, asks
  // what to do with them. `should_close` tells when the window may close.
  void RequestClose();
  bool should_close() const;

  // Returns what to show, and then runs the commands that the user gave.
  Canvas Draw(const Frame& frame);

  // What the pointer should look like, as of the last frame.
  CursorShape cursor() const;
  // Whether the pointer should be hidden and held, because the game wants it.
  bool locks_cursor() const;

  struct Parts;  // Internal. Keeps ImGui out of this header.
  Parts& parts() { return *parts_; }

 private:
  const std::unique_ptr<Parts> parts_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_EDITOR_UI_H_
