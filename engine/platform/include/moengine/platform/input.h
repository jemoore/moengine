// What the player wants: the state of actions, buttons and the mouse.

#ifndef MOENGINE_PLATFORM_INPUT_H_
#define MOENGINE_PLATFORM_INPUT_H_

#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "moengine/core/json.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/platform/input_types.h"

namespace moengine {

// Which buttons mean what in a game.
struct InputMap {
  struct Axis {
    std::vector<Button> negative;  // Each side counts as -1 or 1.
    std::vector<Button> positive;
    std::vector<GamepadAxis> analog;

    friend bool operator==(const Axis&, const Axis&) = default;
  };

  std::map<std::string, std::vector<Button>, std::less<>> actions;
  std::map<std::string, Axis, std::less<>> axes;
  // How far gamepad sticks can be from the middle and still count as released,
  // from 0 to 0.9. They never rest exactly there.
  float dead_zone = 0.15f;

  friend bool operator==(const InputMap&, const InputMap&) = default;
};

// The format in project.json:
//
//   { "actions": { "jump": ["Space", "GamepadA"] },
//     "axes": { "move_x": { "negative": ["A"], "positive": ["D"],
//                           "analog": ["GamepadLeftX"] } },
//     "dead_zone": 0.15 }
//
// Everything is optional. Fails for unknown fields and names.
StatusOr<InputMap> ReadInputMap(const Json& json);
Json WriteInputMap(const InputMap& map);

// Everything that happens goes through Handle, whether it comes from a window,
// a test or an agent.
//
// A press lasts for one fixed step and one frame, however many of the other
// there are in between. So neither physics nor drawing misses or repeats it.
// Not thread-safe.
class Input {
 public:
  explicit Input(InputMap map = {}) { SetMap(std::move(map)); }

  // What is held stays held, but does not count as pressed again.
  void SetMap(InputMap map);
  const InputMap& map() const { return map_; }

  // Fails for actions and axes that are not in the map, and for numbers that
  // are not finite.
  Status Handle(const InputEvent& event);

  // From here on, everything below tells what is new for this fixed step, or
  // for this frame.
  void BeginFixedStep() { Begin(kFixedStep); }
  void BeginFrame() { Begin(kFrame); }

  // ---- Actions and axes: these fail if the map does not have them ---------

  // Also true if it was held only shortly, since the last step or frame.
  StatusOr<bool> IsDown(std::string_view action) const;
  // Whether it was pressed or released since the last step or frame. An action
  // is pressed with the first of its buttons, and released with the last one.
  StatusOr<bool> IsPressed(std::string_view action) const;
  StatusOr<bool> IsReleased(std::string_view action) const;
  // From -1 to 1.
  StatusOr<float> Axis(std::string_view axis) const;

  // ---- Devices ------------------------------------------------------------

  bool IsButtonDown(Button button) const;
  // Whether it was pressed since the last step or frame.
  bool IsButtonPressed(Button button) const;
  const Vec2& mouse_position() const { return mouse_position_; }
  // Since the last step or frame.
  const Vec2& mouse_delta() const { return current_[phase_].mouse_delta; }
  const Vec2& scroll() const { return current_[phase_].scroll; }

 private:
  enum Phase : size_t { kFixedStep, kFrame, kPhaseCount };

  // Something that is up or down.
  class Signal {
   public:
    void Set(bool down);
    // Without counting as pressed or released.
    void Reset(bool down) { *this = Signal(), down_ = down; }
    void Begin(Phase phase);
    bool is_down_now() const { return down_; }
    bool IsDown(Phase phase) const { return down_ || current_[phase].pressed; }
    bool IsPressed(Phase phase) const { return current_[phase].pressed; }
    bool IsReleased(Phase phase) const { return current_[phase].released; }

   private:
    struct Changes {
      bool pressed = false;
      bool released = false;
    };
    bool down_ = false;
    std::array<Changes, kPhaseCount> pending_;
    std::array<Changes, kPhaseCount> current_;
  };
  struct Action {
    Signal signal;
    bool held = false;  // By an ActionEvent.
  };
  struct Movement {
    Vec2 mouse_delta = Vec2(0);
    Vec2 scroll = Vec2(0);
  };

  Status On(const ButtonEvent& event);
  Status On(const GamepadAxisEvent& event);
  Status On(const MouseMoveEvent& event);
  Status On(const ScrollEvent& event);
  Status On(const TextEvent& event);
  Status On(const FocusLostEvent& event);
  Status On(const ActionEvent& event);
  Status On(const AxisEvent& event);

  void Begin(Phase phase);
  void SetButton(Button button, bool down);
  bool ShouldBeDown(const std::string& name, const Action& action) const;
  void UpdateActions();
  float AnalogValue(GamepadAxis axis) const;
  StatusOr<const Signal*> FindAction(std::string_view name) const;

  InputMap map_;
  Phase phase_ = kFrame;

  std::array<Signal, kButtonCount> buttons_;
  std::map<std::string, Action, std::less<>> actions_;
  std::array<float, kGamepadAxisCount> gamepad_ = {};
  std::map<std::string, float, std::less<>> added_to_axes_;

  Vec2 mouse_position_ = Vec2(0);
  std::array<Movement, kPhaseCount> pending_;
  std::array<Movement, kPhaseCount> current_;
};

}  // namespace moengine

#endif  // MOENGINE_PLATFORM_INPUT_H_
