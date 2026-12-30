#include "game_panel.h"

#include <imgui.h>

#include <algorithm>
#include <cstdint>
#include <variant>

#include "moengine/editor/editor.h"
#include "moengine/renderer/canvas.h"
#include "moengine/renderer/render_scene.h"

namespace moengine {

bool GamePanel::IsInPicture(const Vec2& position) const {
  return glm::all(glm::greaterThanEqual(position, image_min_)) &&
         glm::all(glm::lessThan(position, image_min_ + image_size_));
}

void GamePanel::GiveBack() {
  if (!has_input_) return;
  has_input_ = false;
  locks_cursor_ = false;
  // Or it would believe that its keys are held for ever.
  send_(FocusLostEvent());
}

void GamePanel::SendPointer(const Vec2& position, const Vec2& delta) {
  // The game sees its own screen, which may be larger or smaller.
  const Vec2 scale = screen_size_ / glm::max(image_size_, Vec2(1));
  send_(MouseMoveEvent{.position = (position - image_min_) * scale,
                       .delta = delta * scale});
}

bool GamePanel::Handle(const InputEvent& event) {
  const auto* const button = std::get_if<ButtonEvent>(&event);
  const auto* const move = std::get_if<MouseMoveEvent>(&event);
  if (button && (button->button == Button::kLeftShift ||
                 button->button == Button::kRightShift)) {
    shift_ = button->down;
  }
  if (move) pointer_ = move->position;
  if (std::holds_alternative<FocusLostEvent>(event)) {
    shift_ = false;
    GiveBack();
    return true;
  }
  if (!has_input_) return true;

  if (button && button->down) {
    const bool is_mouse = button->button >= Button::kMouseLeft &&
                          button->button <= Button::kMouse5;
    if (button->button == Button::kEscape && shift_) {
      GiveBack();
      return false;
    }
    if (is_mouse && !locks_cursor_ && !IsInPicture(pointer_)) {
      GiveBack();
      return true;
    }
  }
  if (move) {
    SendPointer(move->position, move->delta);
    // So that ImGui knows where the pointer is.
    return !locks_cursor_;
  }
  send_(event);
  // Something may have been pressed before the game got the input.
  return button && !button->down;
}

void GamePanel::Draw(UiContext& context, ImGuiHost& host) {
  const PlayMode* const play = context.editor.play();
  const bool is_running = play && play->game();
  if (!is_running) GiveBack();
  if (is_running && !was_running_) ImGui::SetNextWindowFocus();
  if (!is_running && was_running_) ImGui::SetWindowFocus("Scene");
  was_running_ = is_running;
  const bool is_open = ImGui::Begin("Game");
  if (!is_open || !is_running) {
    if (is_open) {
      ImGui::TextDisabled("Press Play to start the game with the open scene.");
    }
    // What cannot be seen cannot be played.
    GiveBack();
    image_size_ = Vec2(0);
    ImGui::End();
    return;
  }
  if (play->game()->has_quit()) {
    GiveBack();
    ImGui::TextDisabled("The game has ended itself.");
  } else if (has_input_) {
    ImGui::TextDisabled("Shift+Escape takes the mouse and the keys back.");
  } else {
    ImGui::TextDisabled("Click the picture to play.");
  }

  // As large as possible without changing its shape.
  screen_size_ = play->start().screen_size;
  const ImVec2 room = ImGui::GetContentRegionAvail();
  const float zoom = std::min(room.x / screen_size_.x, room.y / screen_size_.y);
  image_size_ = glm::clamp(glm::floor(screen_size_ * zoom), Vec2(1),
                           Vec2(static_cast<float>(kMaxRenderSize)));
  const ImVec2 corner = ImGui::GetCursorScreenPos();
  image_min_ = glm::floor(Vec2(corner.x + (room.x - image_size_.x) / 2,
                               corner.y + (room.y - image_size_.y) / 2));
  ImGui::SetCursorScreenPos(ImVec2(image_min_.x, image_min_.y));
  ImGui::Image(host.View({.scene = play->GamePicture(),
                          .width = static_cast<uint32_t>(image_size_.x),
                          .height = static_cast<uint32_t>(image_size_.y)}),
               ImVec2(image_size_.x, image_size_.y));
  if (send_ && ImGui::IsItemClicked() && !play->game()->has_quit()) {
    has_input_ = true;
    // The game has not heard of the pointer so far.
    SendPointer(pointer_, Vec2(0));
  }
  locks_cursor_ = has_input_ && play->wants_cursor_locked();
  ImGui::End();
}

}  // namespace moengine
