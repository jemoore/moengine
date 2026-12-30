#include "moengine/platform/input.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace moengine {
namespace {

constexpr float kMaxDeadZone = 0.9f;

Status Invalid(std::string message) {
  return Status(StatusCode::kInvalidArgument, std::move(message));
}

Status RequireObject(const Json& json) {
  if (json.is_object()) return OkStatus();
  return Invalid("must be an object");
}

// Reads a list of names, each with `find`.
template <typename T>
StatusOr<std::vector<T>> ReadNames(const Json& json,
                                   StatusOr<T> (*find)(std::string_view)) {
  if (!json.is_array()) return Invalid("must be a list of names");
  std::vector<T> result;
  for (const Json& name : json) {
    if (!name.is_string()) return Invalid("must be a list of names");
    MO_ASSIGN_OR_RETURN(const T value,
                        find(name.get_ref<const std::string&>()));
    result.push_back(value);
  }
  return result;
}

template <typename T>
Json WriteNames(const std::vector<T>& values, std::string_view (*name)(T)) {
  Json result = Json::array();
  for (const T value : values) result.push_back(name(value));
  return result;
}

StatusOr<InputMap::Axis> ReadAxis(const Json& json) {
  MO_RETURN_IF_ERROR(RequireObject(json));
  InputMap::Axis axis;
  for (const auto& [key, value] : json.items()) {
    if (key == "negative") {
      MO_ASSIGN_OR_RETURN(axis.negative, ReadNames(value, &FindButton));
    } else if (key == "positive") {
      MO_ASSIGN_OR_RETURN(axis.positive, ReadNames(value, &FindButton));
    } else if (key == "analog") {
      MO_ASSIGN_OR_RETURN(axis.analog, ReadNames(value, &FindGamepadAxis));
    } else {
      return Invalid(std::format("has an unknown field \"{}\"", key));
    }
  }
  return axis;
}

StatusOr<InputMap> ReadFields(const Json& json) {
  MO_RETURN_IF_ERROR(RequireObject(json));
  InputMap map;
  for (const auto& [key, value] : json.items()) {
    if (key == "actions") {
      MO_RETURN_IF_ERROR(RequireObject(value).WithContext("actions"));
      for (const auto& [name, buttons] : value.items()) {
        StatusOr<std::vector<Button>> read = ReadNames(buttons, &FindButton);
        if (!read.ok()) {
          return read.status().WithContext(std::format("action \"{}\"", name));
        }
        map.actions.emplace(name, *std::move(read));
      }
    } else if (key == "axes") {
      MO_RETURN_IF_ERROR(RequireObject(value).WithContext("axes"));
      for (const auto& [name, axis] : value.items()) {
        StatusOr<InputMap::Axis> read = ReadAxis(axis);
        if (!read.ok()) {
          return read.status().WithContext(std::format("axis \"{}\"", name));
        }
        map.axes.emplace(name, *std::move(read));
      }
    } else if (key == "dead_zone") {
      // Compared before the conversion, which cannot represent everything.
      if (!value.is_number() ||
          !(value.get<double>() >= 0 && value.get<double>() <= 0.9)) {
        return Invalid("dead_zone must be from 0 to 0.9");
      }
      map.dead_zone = value.get<float>();
    } else {
      return Invalid(std::format("has an unknown field \"{}\"", key));
    }
  }
  return map;
}

bool IsFinite(const Vec2& v) {
  return std::isfinite(v.x) && std::isfinite(v.y);
}

Status NotFinite() { return Invalid("the numbers must be finite"); }

Status NotFound(std::string_view kind, std::string_view name) {
  return Status(StatusCode::kNotFound,
                std::format("the project has no input {} \"{}\"", kind, name));
}

}  // namespace

// ---- InputMap --------------------------------------------------------------

StatusOr<InputMap> ReadInputMap(const Json& json) {
  StatusOr<InputMap> map = ReadFields(json);
  if (!map.ok()) return map.status().WithContext("input");
  return map;
}

Json WriteInputMap(const InputMap& map) {
  Json actions = Json::object();
  for (const auto& [name, buttons] : map.actions) {
    actions[name] = WriteNames(buttons, &ButtonName);
  }
  Json axes = Json::object();
  for (const auto& [name, axis] : map.axes) {
    axes[name] = {{"negative", WriteNames(axis.negative, &ButtonName)},
                  {"positive", WriteNames(axis.positive, &ButtonName)},
                  {"analog", WriteNames(axis.analog, &GamepadAxisName)}};
  }
  return {{"actions", std::move(actions)},
          {"axes", std::move(axes)},
          {"dead_zone", map.dead_zone}};
}

// ---- Input::Signal ---------------------------------------------------------

void Input::Signal::Set(bool down) {
  if (down == down_) return;
  down_ = down;
  for (Changes& changes : pending_) {
    (down ? changes.pressed : changes.released) = true;
  }
}

void Input::Signal::Begin(Phase phase) {
  current_[phase] = std::exchange(pending_[phase], {});
}

// ---- Input -----------------------------------------------------------------

void Input::SetMap(InputMap map) {
  map_ = std::move(map);
  map_.dead_zone = std::clamp(map_.dead_zone, 0.0f, kMaxDeadZone);
  std::map<std::string, Action, std::less<>> actions;
  for (const auto& [name, buttons] : map_.actions) {
    Action& action = actions[name];
    if (const auto it = actions_.find(name); it != actions_.end()) {
      action = it->second;
    }
    action.signal.Reset(ShouldBeDown(name, action));
  }
  actions_ = std::move(actions);
  std::erase_if(added_to_axes_, [&](const auto& entry) {
    return !map_.axes.contains(entry.first);
  });
}

Status Input::Handle(const InputEvent& event) {
  return std::visit([this](const auto& e) { return On(e); }, event);
}

Status Input::On(const ButtonEvent& event) {
  SetButton(event.button, event.down);
  UpdateActions();
  return OkStatus();
}

Status Input::On(const GamepadAxisEvent& event) {
  if (!std::isfinite(event.value)) return NotFinite();
  gamepad_.at(static_cast<size_t>(event.axis)) =
      std::clamp(event.value, -1.0f, 1.0f);
  return OkStatus();
}

Status Input::On(const MouseMoveEvent& event) {
  if (!IsFinite(event.position) || !IsFinite(event.delta)) return NotFinite();
  mouse_position_ = event.position;
  for (Movement& movement : pending_) movement.mouse_delta += event.delta;
  return OkStatus();
}

Status Input::On(const ScrollEvent& event) {
  if (!IsFinite(event.delta)) return NotFinite();
  for (Movement& movement : pending_) movement.scroll += event.delta;
  return OkStatus();
}

// Games have no text fields.
Status Input::On(const TextEvent& /*event*/) { return OkStatus(); }

Status Input::On(const FocusLostEvent& /*event*/) {
  for (size_t i = 0; i < kButtonCount; ++i) {
    SetButton(static_cast<Button>(i), false);
  }
  gamepad_.fill(0);
  UpdateActions();
  return OkStatus();
}

Status Input::On(const ActionEvent& event) {
  const auto it = actions_.find(event.action);
  if (it == actions_.end()) return NotFound("action", event.action);
  it->second.held = event.down;
  UpdateActions();
  return OkStatus();
}

Status Input::On(const AxisEvent& event) {
  if (!map_.axes.contains(event.axis)) return NotFound("axis", event.axis);
  if (!std::isfinite(event.value)) return NotFinite();
  added_to_axes_[event.axis] = std::clamp(event.value, -1.0f, 1.0f);
  return OkStatus();
}

void Input::Begin(Phase phase) {
  phase_ = phase;
  for (Signal& button : buttons_) button.Begin(phase);
  for (auto& [name, action] : actions_) action.signal.Begin(phase);
  current_[phase] = std::exchange(pending_[phase], {});
}

void Input::SetButton(Button button, bool down) {
  buttons_.at(static_cast<size_t>(button)).Set(down);
}

bool Input::ShouldBeDown(const std::string& name, const Action& action) const {
  return action.held ||
         std::ranges::any_of(map_.actions.at(name), [&](Button button) {
           return buttons_.at(static_cast<size_t>(button)).is_down_now();
         });
}

void Input::UpdateActions() {
  for (auto& [name, action] : actions_) {
    action.signal.Set(ShouldBeDown(name, action));
  }
}

float Input::AnalogValue(GamepadAxis axis) const {
  const auto value = [&](GamepadAxis a) {
    return gamepad_.at(static_cast<size_t>(a));
  };
  const auto stick = [&](GamepadAxis other) {
    // By the distance from the middle, so that directions stay exact, and
    // without a jump at the edge of the dead zone.
    const float distance = std::hypot(value(axis), value(other));
    if (distance <= map_.dead_zone) return 0.0f;
    const float wanted =
        std::min((distance - map_.dead_zone) / (1 - map_.dead_zone), 1.0f);
    return value(axis) / distance * wanted;
  };
  switch (axis) {
    case GamepadAxis::kLeftX:
      return stick(GamepadAxis::kLeftY);
    case GamepadAxis::kLeftY:
      return stick(GamepadAxis::kLeftX);
    case GamepadAxis::kRightX:
      return stick(GamepadAxis::kRightY);
    case GamepadAxis::kRightY:
      return stick(GamepadAxis::kRightX);
    case GamepadAxis::kLeftTrigger:
    case GamepadAxis::kRightTrigger:
      return std::max(value(axis), 0.0f);
  }
  return 0;
}

StatusOr<const Input::Signal*> Input::FindAction(std::string_view name) const {
  const auto it = actions_.find(name);
  if (it == actions_.end()) return NotFound("action", name);
  return &it->second.signal;
}

StatusOr<bool> Input::IsDown(std::string_view action) const {
  MO_ASSIGN_OR_RETURN(const Signal* const signal, FindAction(action));
  return signal->IsDown(phase_);
}

StatusOr<bool> Input::IsPressed(std::string_view action) const {
  MO_ASSIGN_OR_RETURN(const Signal* const signal, FindAction(action));
  return signal->IsPressed(phase_);
}

StatusOr<bool> Input::IsReleased(std::string_view action) const {
  MO_ASSIGN_OR_RETURN(const Signal* const signal, FindAction(action));
  return signal->IsReleased(phase_);
}

StatusOr<float> Input::Axis(std::string_view axis) const {
  const auto it = map_.axes.find(axis);
  if (it == map_.axes.end()) return NotFound("axis", axis);
  const auto any_down = [&](const std::vector<Button>& buttons) {
    return std::ranges::any_of(
        buttons, [&](Button button) { return IsButtonDown(button); });
  };
  float value = 0;
  if (any_down(it->second.negative)) value -= 1;
  if (any_down(it->second.positive)) value += 1;
  for (const GamepadAxis analog : it->second.analog) {
    value += AnalogValue(analog);
  }
  if (const auto added = added_to_axes_.find(axis);
      added != added_to_axes_.end()) {
    value += added->second;
  }
  return std::clamp(value, -1.0f, 1.0f);
}

bool Input::IsButtonDown(Button button) const {
  return buttons_.at(static_cast<size_t>(button)).IsDown(phase_);
}

bool Input::IsButtonPressed(Button button) const {
  return buttons_.at(static_cast<size_t>(button)).IsPressed(phase_);
}

}  // namespace moengine
