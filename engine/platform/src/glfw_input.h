// Translates what GLFW reports to input events.

#ifndef MOENGINE_PLATFORM_SRC_GLFW_INPUT_H_
#define MOENGINE_PLATFORM_SRC_GLFW_INPUT_H_

#include <GLFW/glfw3.h>

#include <array>
#include <optional>
#include <span>
#include <vector>

#include "moengine/platform/input_types.h"

namespace moengine {

// Nothing for keys that have no Button.
std::optional<Button> ButtonFromGlfwKey(int key);
std::optional<Button> ButtonFromGlfwMouseButton(int button);

// Turns the states of all gamepads into events of one.
class GamepadReader {
 public:
  // Adds an event for each difference from the last call.
  void Update(std::span<const GLFWgamepadstate> gamepads,
              std::vector<InputEvent>& events);
  // Starts again with nothing pressed, without events.
  void Reset() { *this = {}; }

 private:
  static constexpr size_t kButtons = GLFW_GAMEPAD_BUTTON_LAST + 1;
  std::array<bool, kButtons> buttons_ = {};
  std::array<float, kGamepadAxisCount> axes_ = {};
};

}  // namespace moengine

#endif  // MOENGINE_PLATFORM_SRC_GLFW_INPUT_H_
