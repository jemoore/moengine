#include "moengine/platform/input_types.h"

#include <algorithm>
#include <array>
#include <format>
#include <span>

#include "moengine/core/suggest.h"

namespace moengine {
namespace {

// In the order of the constants.
constexpr auto kButtonNames = std::to_array<std::string_view>({
    "A",
    "B",
    "C",
    "D",
    "E",
    "F",
    "G",
    "H",
    "I",
    "J",
    "K",
    "L",
    "M",
    "N",
    "O",
    "P",
    "Q",
    "R",
    "S",
    "T",
    "U",
    "V",
    "W",
    "X",
    "Y",
    "Z",
    "0",
    "1",
    "2",
    "3",
    "4",
    "5",
    "6",
    "7",
    "8",
    "9",
    "F1",
    "F2",
    "F3",
    "F4",
    "F5",
    "F6",
    "F7",
    "F8",
    "F9",
    "F10",
    "F11",
    "F12",
    "Up",
    "Down",
    "Left",
    "Right",
    "Space",
    "Enter",
    "Escape",
    "Tab",
    "Backspace",
    "Insert",
    "Delete",
    "Home",
    "End",
    "PageUp",
    "PageDown",
    "LeftShift",
    "RightShift",
    "LeftControl",
    "RightControl",
    "LeftAlt",
    "RightAlt",
    "LeftSuper",
    "RightSuper",
    "Minus",
    "Equal",
    "LeftBracket",
    "RightBracket",
    "Backslash",
    "Semicolon",
    "Apostrophe",
    "Comma",
    "Period",
    "Slash",
    "GraveAccent",
    "CapsLock",
    "ScrollLock",
    "NumLock",
    "PrintScreen",
    "Pause",
    "Menu",
    "Keypad0",
    "Keypad1",
    "Keypad2",
    "Keypad3",
    "Keypad4",
    "Keypad5",
    "Keypad6",
    "Keypad7",
    "Keypad8",
    "Keypad9",
    "KeypadDecimal",
    "KeypadDivide",
    "KeypadMultiply",
    "KeypadSubtract",
    "KeypadAdd",
    "KeypadEnter",
    "KeypadEqual",
    "MouseLeft",
    "MouseRight",
    "MouseMiddle",
    "Mouse4",
    "Mouse5",
    "GamepadA",
    "GamepadB",
    "GamepadX",
    "GamepadY",
    "GamepadLeftBumper",
    "GamepadRightBumper",
    "GamepadBack",
    "GamepadStart",
    "GamepadGuide",
    "GamepadLeftStick",
    "GamepadRightStick",
    "GamepadUp",
    "GamepadRight",
    "GamepadDown",
    "GamepadLeft",
});
static_assert(kButtonNames.size() == kButtonCount);

constexpr auto kAxisNames = std::to_array<std::string_view>({
    "GamepadLeftX",
    "GamepadLeftY",
    "GamepadRightX",
    "GamepadRightY",
    "GamepadLeftTrigger",
    "GamepadRightTrigger",
});
static_assert(kAxisNames.size() == kGamepadAxisCount);

template <typename T>
StatusOr<T> Find(std::span<const std::string_view> names, std::string_view kind,
                 std::string_view name) {
  const auto it = std::ranges::find(names, name);
  if (it == names.end()) {
    return Status(StatusCode::kNotFound,
                  std::format("there is no {} \"{}\"{}", kind, name,
                              DidYouMean(name, names)));
  }
  return static_cast<T>(it - names.begin());
}

}  // namespace

std::string_view ButtonName(Button button) {
  return kButtonNames.at(static_cast<size_t>(button));
}

std::string_view GamepadAxisName(GamepadAxis axis) {
  return kAxisNames.at(static_cast<size_t>(axis));
}

StatusOr<Button> FindButton(std::string_view name) {
  return Find<Button>(kButtonNames, "key or button", name);
}

StatusOr<GamepadAxis> FindGamepadAxis(std::string_view name) {
  return Find<GamepadAxis>(kAxisNames, "gamepad axis", name);
}

}  // namespace moengine
