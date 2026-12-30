// Buttons, axes and events of keyboard, mouse and gamepads.

#ifndef MOENGINE_PLATFORM_INPUT_TYPES_H_
#define MOENGINE_PLATFORM_INPUT_TYPES_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <variant>

#include "moengine/core/math.h"
#include "moengine/core/status.h"

namespace moengine {

// Keys are named after what is printed on them on a US keyboard, and mean a
// place on the keyboard. So "W", "A", "S" and "D" lie together everywhere.
// clang-format off
enum class Button : uint8_t {
  kA, kB, kC, kD, kE, kF, kG, kH, kI, kJ, kK, kL, kM,
  kN, kO, kP, kQ, kR, kS, kT, kU, kV, kW, kX, kY, kZ,
  k0, k1, k2, k3, k4, k5, k6, k7, k8, k9,
  kF1, kF2, kF3, kF4, kF5, kF6, kF7, kF8, kF9, kF10, kF11, kF12,
  kUp, kDown, kLeft, kRight,
  kSpace, kEnter, kEscape, kTab, kBackspace, kInsert, kDelete,
  kHome, kEnd, kPageUp, kPageDown,
  kLeftShift, kRightShift, kLeftControl, kRightControl,
  kLeftAlt, kRightAlt, kLeftSuper, kRightSuper,
  kMinus, kEqual, kLeftBracket, kRightBracket, kBackslash, kSemicolon,
  kApostrophe, kComma, kPeriod, kSlash, kGraveAccent,
  kCapsLock, kScrollLock, kNumLock, kPrintScreen, kPause, kMenu,
  kKeypad0, kKeypad1, kKeypad2, kKeypad3, kKeypad4,
  kKeypad5, kKeypad6, kKeypad7, kKeypad8, kKeypad9,
  kKeypadDecimal, kKeypadDivide, kKeypadMultiply, kKeypadSubtract,
  kKeypadAdd, kKeypadEnter, kKeypadEqual,
  kMouseLeft, kMouseRight, kMouseMiddle, kMouse4, kMouse5,
  // In the places of an Xbox controller.
  kGamepadA, kGamepadB, kGamepadX, kGamepadY,
  kGamepadLeftBumper, kGamepadRightBumper,
  kGamepadBack, kGamepadStart, kGamepadGuide,
  kGamepadLeftStick, kGamepadRightStick,
  kGamepadUp, kGamepadRight, kGamepadDown, kGamepadLeft,
};
// clang-format on
inline constexpr size_t kButtonCount =
    static_cast<size_t>(Button::kGamepadLeft) + 1;

enum class GamepadAxis : uint8_t {
  kLeftX,  // From -1, left, to 1, right.
  kLeftY,  // From -1, down, to 1, up.
  kRightX,
  kRightY,
  kLeftTrigger,  // From 0 to 1.
  kRightTrigger,
};
inline constexpr size_t kGamepadAxisCount = 6;

// The name in files and scripts: that of the constant without the "k", such as
// "W", "Space", "MouseLeft", "GamepadA" or "GamepadLeftX".
std::string_view ButtonName(Button button);
std::string_view GamepadAxisName(GamepadAxis axis);
// Fail if there is no such name.
StatusOr<Button> FindButton(std::string_view name);
StatusOr<GamepadAxis> FindGamepadAxis(std::string_view name);

// ---- Events ----------------------------------------------------------------

struct ButtonEvent {
  Button button = Button::kA;
  bool down = false;
};
// All gamepads together act as one.
struct GamepadAxisEvent {
  GamepadAxis axis = GamepadAxis::kLeftX;
  float value = 0;
};
struct MouseMoveEvent {
  Vec2 position = Vec2(0);  // Pixels from the top left corner of the window.
  Vec2 delta = Vec2(0);     // Differs from the position's if it is locked.
};
struct ScrollEvent {
  Vec2 delta = Vec2(0);  // Y is positive away from the user.
};
// A character that the user typed, for text fields. Held keys repeat it.
struct TextEvent {
  char32_t character = 0;
};
// The window is no longer in front, so it will not hear of released keys.
struct FocusLostEvent {};
// For tests and agents: holds an action, whatever its buttons do.
struct ActionEvent {
  std::string action;
  bool down = false;
};
// For tests and agents: adds to an axis until it is set to 0 again.
struct AxisEvent {
  std::string axis;
  float value = 0;
};

using InputEvent =
    std::variant<ButtonEvent, GamepadAxisEvent, MouseMoveEvent, ScrollEvent,
                 TextEvent, FocusLostEvent, ActionEvent, AxisEvent>;

}  // namespace moengine

#endif  // MOENGINE_PLATFORM_INPUT_TYPES_H_
