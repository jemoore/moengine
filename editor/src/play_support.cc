#include "play_support.h"

#include <cmath>
#include <cstddef>
#include <string_view>
#include <vector>

#include "moengine/reflect/suggest.h"

namespace moengine {

std::string ValidUtf8(const std::string& text) {
  if (WriteJson(text, JsonStyle::kCompact).ok()) return text;
  std::string ascii = text;
  for (char& c : ascii) {
    if (static_cast<unsigned char>(c) >= 0x80) c = '?';
  }
  return ascii;
}

StatusOr<InputEvent> EventFor(const InputMap& map, const std::string& name,
                              bool down) {
  if (map.actions.contains(name)) {
    return InputEvent(ActionEvent{.action = name, .down = down});
  }
  if (const StatusOr<Button> button = FindButton(name); button.ok()) {
    return InputEvent(ButtonEvent{.button = *button, .down = down});
  }
  std::vector<std::string_view> names;
  names.reserve(map.actions.size() + kButtonCount);
  for (const auto& [action, buttons] : map.actions) names.push_back(action);
  for (size_t i = 0; i < kButtonCount; ++i) {
    names.push_back(ButtonName(static_cast<Button>(i)));
  }
  return Status(StatusCode::kNotFound, "there is no action or button \"" +
                                           name + "\"" +
                                           DidYouMean(name, names));
}

StatusOr<InputEvent> AxisEventFor(const InputMap& map, const std::string& axis,
                                  const Json& value) {
  if (!map.axes.contains(axis)) {
    std::vector<std::string_view> names;
    names.reserve(map.axes.size());
    for (const auto& [name, buttons] : map.axes) names.push_back(name);
    return Status(StatusCode::kNotFound, "the project has no axis \"" + axis +
                                             "\"" + DidYouMean(axis, names));
  }
  if (!value.is_number() || !(std::abs(value.get<double>()) <= 1)) {
    return Status(StatusCode::kInvalidArgument,
                  "the value of an axis is a number from -1 to 1");
  }
  return InputEvent(AxisEvent{.axis = axis, .value = value.get<float>()});
}

}  // namespace moengine
