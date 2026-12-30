// The contents of the editor's window.

#ifndef MOENGINE_EDITOR_UI_EDITOR_UI_H_
#define MOENGINE_EDITOR_UI_EDITOR_UI_H_

#include <functional>
#include <memory>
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
    // Those of the window. May be missing.
    std::function<std::string()> get_clipboard;
    std::function<void(const std::string&)> set_clipboard;
  };

  struct Frame {
    Vec2 size = Vec2(0);  // In pixels.
    float scale = 1;      // See Window::ContentScale.
    float seconds = 0;    // Since the last frame.
  };

  explicit EditorUi(Options options);
  ~EditorUi();
  EditorUi(const EditorUi&) = delete;
  EditorUi& operator=(const EditorUi&) = delete;

  void Handle(const InputEvent& event);

  // Returns what to show, and then runs the commands that the user gave.
  Canvas Draw(const Frame& frame);

  // What the pointer should look like, as of the last frame.
  CursorShape cursor() const;

  struct Parts;  // Internal. Keeps ImGui out of this header.
  Parts& parts() { return *parts_; }

 private:
  const std::unique_ptr<Parts> parts_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_EDITOR_UI_H_
