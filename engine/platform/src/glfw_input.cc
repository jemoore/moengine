#include "glfw_input.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace moengine {
namespace {

// The button that is `offset` places after `first`.
Button Offset(Button first, int offset) {
  return static_cast<Button>(static_cast<int>(first) + offset);
}

// In the order of GLFW's constants.
constexpr auto kGamepadButtons = std::to_array<Button>({
    Button::kGamepadA,
    Button::kGamepadB,
    Button::kGamepadX,
    Button::kGamepadY,
    Button::kGamepadLeftBumper,
    Button::kGamepadRightBumper,
    Button::kGamepadBack,
    Button::kGamepadStart,
    Button::kGamepadGuide,
    Button::kGamepadLeftStick,
    Button::kGamepadRightStick,
    Button::kGamepadUp,
    Button::kGamepadRight,
    Button::kGamepadDown,
    Button::kGamepadLeft,
});
static_assert(kGamepadButtons.size() == GLFW_GAMEPAD_BUTTON_LAST + 1);

// In our order and directions.
float AxisValue(const GLFWgamepadstate& gamepad, GamepadAxis axis) {
  const float value = gamepad.axes[static_cast<size_t>(axis)];
  switch (axis) {
    case GamepadAxis::kLeftX:
    case GamepadAxis::kRightX:
      return value;
    case GamepadAxis::kLeftY:
    case GamepadAxis::kRightY:
      return -value;  // GLFW's points down.
    case GamepadAxis::kLeftTrigger:
    case GamepadAxis::kRightTrigger:
      return (value + 1) / 2;
  }
  return 0;
}

}  // namespace

std::optional<Button> ButtonFromGlfwKey(int key) {
  if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z) {
    return Offset(Button::kA, key - GLFW_KEY_A);
  }
  if (key >= GLFW_KEY_0 && key <= GLFW_KEY_9) {
    return Offset(Button::k0, key - GLFW_KEY_0);
  }
  if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F12) {
    return Offset(Button::kF1, key - GLFW_KEY_F1);
  }
  if (key >= GLFW_KEY_KP_0 && key <= GLFW_KEY_KP_9) {
    return Offset(Button::kKeypad0, key - GLFW_KEY_KP_0);
  }
  switch (key) {
    case GLFW_KEY_UP:
      return Button::kUp;
    case GLFW_KEY_DOWN:
      return Button::kDown;
    case GLFW_KEY_LEFT:
      return Button::kLeft;
    case GLFW_KEY_RIGHT:
      return Button::kRight;
    case GLFW_KEY_SPACE:
      return Button::kSpace;
    case GLFW_KEY_ENTER:
      return Button::kEnter;
    case GLFW_KEY_ESCAPE:
      return Button::kEscape;
    case GLFW_KEY_TAB:
      return Button::kTab;
    case GLFW_KEY_BACKSPACE:
      return Button::kBackspace;
    case GLFW_KEY_INSERT:
      return Button::kInsert;
    case GLFW_KEY_DELETE:
      return Button::kDelete;
    case GLFW_KEY_HOME:
      return Button::kHome;
    case GLFW_KEY_END:
      return Button::kEnd;
    case GLFW_KEY_PAGE_UP:
      return Button::kPageUp;
    case GLFW_KEY_PAGE_DOWN:
      return Button::kPageDown;
    case GLFW_KEY_LEFT_SHIFT:
      return Button::kLeftShift;
    case GLFW_KEY_RIGHT_SHIFT:
      return Button::kRightShift;
    case GLFW_KEY_LEFT_CONTROL:
      return Button::kLeftControl;
    case GLFW_KEY_RIGHT_CONTROL:
      return Button::kRightControl;
    case GLFW_KEY_LEFT_ALT:
      return Button::kLeftAlt;
    case GLFW_KEY_RIGHT_ALT:
      return Button::kRightAlt;
    case GLFW_KEY_LEFT_SUPER:
      return Button::kLeftSuper;
    case GLFW_KEY_RIGHT_SUPER:
      return Button::kRightSuper;
    case GLFW_KEY_MINUS:
      return Button::kMinus;
    case GLFW_KEY_EQUAL:
      return Button::kEqual;
    case GLFW_KEY_LEFT_BRACKET:
      return Button::kLeftBracket;
    case GLFW_KEY_RIGHT_BRACKET:
      return Button::kRightBracket;
    case GLFW_KEY_BACKSLASH:
      return Button::kBackslash;
    case GLFW_KEY_SEMICOLON:
      return Button::kSemicolon;
    case GLFW_KEY_APOSTROPHE:
      return Button::kApostrophe;
    case GLFW_KEY_COMMA:
      return Button::kComma;
    case GLFW_KEY_PERIOD:
      return Button::kPeriod;
    case GLFW_KEY_SLASH:
      return Button::kSlash;
    case GLFW_KEY_GRAVE_ACCENT:
      return Button::kGraveAccent;
    case GLFW_KEY_CAPS_LOCK:
      return Button::kCapsLock;
    case GLFW_KEY_SCROLL_LOCK:
      return Button::kScrollLock;
    case GLFW_KEY_NUM_LOCK:
      return Button::kNumLock;
    case GLFW_KEY_PRINT_SCREEN:
      return Button::kPrintScreen;
    case GLFW_KEY_PAUSE:
      return Button::kPause;
    case GLFW_KEY_MENU:
      return Button::kMenu;
    case GLFW_KEY_KP_DECIMAL:
      return Button::kKeypadDecimal;
    case GLFW_KEY_KP_DIVIDE:
      return Button::kKeypadDivide;
    case GLFW_KEY_KP_MULTIPLY:
      return Button::kKeypadMultiply;
    case GLFW_KEY_KP_SUBTRACT:
      return Button::kKeypadSubtract;
    case GLFW_KEY_KP_ADD:
      return Button::kKeypadAdd;
    case GLFW_KEY_KP_ENTER:
      return Button::kKeypadEnter;
    case GLFW_KEY_KP_EQUAL:
      return Button::kKeypadEqual;
    default:
      return {};
  }
}

std::optional<Button> ButtonFromGlfwMouseButton(int button) {
  if (button < GLFW_MOUSE_BUTTON_1 || button > GLFW_MOUSE_BUTTON_5) return {};
  return Offset(Button::kMouseLeft, button - GLFW_MOUSE_BUTTON_1);
}

void GamepadReader::Update(std::span<const GLFWgamepadstate> gamepads,
                           std::vector<InputEvent>& events) {
  for (size_t i = 0; i < kButtons; ++i) {
    const bool down =
        std::ranges::any_of(gamepads, [&](const GLFWgamepadstate& gamepad) {
          return gamepad.buttons[i] == GLFW_PRESS;
        });
    if (down == buttons_[i]) continue;
    buttons_[i] = down;
    events.emplace_back(
        ButtonEvent{.button = kGamepadButtons[i], .down = down});
  }
  for (size_t i = 0; i < kGamepadAxisCount; ++i) {
    const auto axis = static_cast<GamepadAxis>(i);
    float strongest = 0;
    for (const GLFWgamepadstate& gamepad : gamepads) {
      const float value = AxisValue(gamepad, axis);
      if (std::abs(value) > std::abs(strongest)) strongest = value;
    }
    if (strongest == axes_[i]) continue;
    axes_[i] = strongest;
    events.emplace_back(GamepadAxisEvent{.axis = axis, .value = strongest});
  }
}

}  // namespace moengine
