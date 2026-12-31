// The running game, and who gets what the user does with the mouse and the
// keyboard.

#ifndef MOENGINE_EDITOR_UI_SRC_GAME_PANEL_H_
#define MOENGINE_EDITOR_UI_SRC_GAME_PANEL_H_

#include <functional>
#include <utility>

#include "imgui_host.h"
#include "moengine/core/math.h"
#include "moengine/editor/play_mode.h"
#include "moengine/platform/input_types.h"
#include "ui_context.h"

namespace moengine {

// Clicking the picture gives the input to the game, until the user presses
// Shift+Escape, clicks elsewhere or goes to another window.
class GamePanel {
 public:
  using SendInput = std::function<void(const InputEvent&)>;

  // Without `send`, one can only watch.
  explicit GamePanel(SendInput send) : send_(std::move(send)) {}

  // Call this for every event. Returns whether ImGui should get it, too.
  bool Handle(const InputEvent& event);
  void Draw(UiContext& context, ImGuiHost& host);

  bool has_input() const { return has_input_; }
  // Whether the pointer has to be hidden and held, as of the last frame.
  bool locks_cursor() const { return locks_cursor_; }

  // For tests: where the picture is.
  const Vec2& image_min() const { return image_min_; }
  const Vec2& image_size() const { return image_size_; }

 private:
  void GiveBack();
  void SendPointer(const Vec2& position, const Vec2& delta);
  bool IsInPicture(const Vec2& position) const;

  const SendInput send_;
  bool was_running_ = false;
  bool has_input_ = false;
  bool locks_cursor_ = false;
  bool shift_ = false;
  Vec2 pointer_ = Vec2(0);
  Vec2 image_min_ = Vec2(0);
  Vec2 image_size_ = Vec2(0);
  Vec2 screen_size_ = Vec2(1);  // That the game sees.
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_GAME_PANEL_H_
