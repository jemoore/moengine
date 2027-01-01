#include "moengine/platform/input.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <set>
#include <string>
#include <string_view>

namespace moengine {
namespace {

using testing::HasSubstr;

class InputTest : public testing::Test {
 protected:
  void Set(Button button, bool down) {
    ASSERT_EQ(input_.Handle(ButtonEvent{button, down}), OkStatus());
  }
  void Press(Button button) { Set(button, true); }
  void Release(Button button) { Set(button, false); }
  void Tilt(GamepadAxis axis, float value) {
    ASSERT_EQ(input_.Handle(GamepadAxisEvent{axis, value}), OkStatus());
  }
  // The state of an action as "down pressed released", with "-" for not.
  std::string State(std::string_view action) const {
    return std::string(*input_.IsDown(action) ? "d" : "-") +
           (*input_.IsPressed(action) ? "p" : "-") +
           (*input_.IsReleased(action) ? "r" : "-");
  }

  Input input_{{.actions = {{"jump", {Button::kSpace, Button::kGamepadA}},
                            {"fire", {Button::kMouseLeft}}},
                .axes = {{"move",
                          {.negative = {Button::kA, Button::kLeft},
                           .positive = {Button::kD},
                           .analog = {GamepadAxis::kLeftX}}},
                         {"gas", {.analog = {GamepadAxis::kRightTrigger}}}},
                .dead_zone = 0.2f}};
};

TEST_F(InputTest, PressLastsForOneStep) {
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "---");
  Press(Button::kSpace);
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "dp-");
  EXPECT_EQ(State("fire"), "---");
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "d--");
  Release(Button::kSpace);
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "--r");
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "---");
}

TEST_F(InputTest, ReachesOneStepAndOneFrame) {
  Press(Button::kSpace);
  // Two frames without a step, and then one with two.
  input_.BeginFrame();
  EXPECT_EQ(State("jump"), "dp-");
  input_.BeginFrame();
  EXPECT_EQ(State("jump"), "d--");
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "dp-");
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "d--");
  input_.BeginFrame();
  EXPECT_EQ(State("jump"), "d--");
}

TEST_F(InputTest, ShortTapsAreNotLost) {
  Press(Button::kSpace);
  Release(Button::kSpace);
  Press(Button::kD);
  Release(Button::kD);
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "dpr");
  EXPECT_TRUE(input_.IsButtonDown(Button::kSpace));
  EXPECT_EQ(*input_.Axis("move"), 1);
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "---");
  EXPECT_FALSE(input_.IsButtonDown(Button::kSpace));
  EXPECT_EQ(*input_.Axis("move"), 0);
}

TEST_F(InputTest, SeveralButtonsAreOneAction) {
  Press(Button::kSpace);
  input_.BeginFixedStep();
  Press(Button::kGamepadA);
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "d--");
  Release(Button::kSpace);
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "d--");
  Release(Button::kGamepadA);
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "--r");
}

TEST_F(InputTest, RepeatedEventsChangeNothing) {
  Press(Button::kSpace);
  input_.BeginFixedStep();
  Press(Button::kSpace);
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "d--");
}

TEST_F(InputTest, AxesJoinButtonsAndSticks) {
  input_.BeginFrame();
  Press(Button::kA);
  EXPECT_EQ(*input_.Axis("move"), -1);
  Press(Button::kLeft);
  EXPECT_EQ(*input_.Axis("move"), -1);
  Press(Button::kD);
  EXPECT_EQ(*input_.Axis("move"), 0);
  Release(Button::kA);
  Release(Button::kLeft);
  Tilt(GamepadAxis::kLeftX, 1);
  EXPECT_EQ(*input_.Axis("move"), 1);  // Not 2.
  Release(Button::kD);
  Tilt(GamepadAxis::kLeftX, -0.6f);
  EXPECT_FLOAT_EQ(*input_.Axis("move"), -0.5f);  // (0.6 - 0.2) / (1 - 0.2).
}

TEST_F(InputTest, SticksHaveARoundDeadZone) {
  Tilt(GamepadAxis::kLeftX, 0.15f);
  EXPECT_EQ(*input_.Axis("move"), 0);
  // The distance from the middle counts, not each axis.
  Tilt(GamepadAxis::kLeftY, 0.2f);
  EXPECT_FLOAT_EQ(*input_.Axis("move"), 0.6f * 0.05f / 0.8f);
  // Some sticks reach further in the corners.
  Tilt(GamepadAxis::kLeftX, 1);
  Tilt(GamepadAxis::kLeftY, 1);
  EXPECT_FLOAT_EQ(*input_.Axis("move"), std::sqrt(0.5f));
  Tilt(GamepadAxis::kRightTrigger, 0.1f);
  EXPECT_FLOAT_EQ(*input_.Axis("gas"), 0.1f);
}

TEST_F(InputTest, MouseMovementAddsUp) {
  const auto move = [&](Vec2 position, Vec2 delta) {
    ASSERT_EQ(input_.Handle(MouseMoveEvent{position, delta}), OkStatus());
  };
  move({10, 20}, {3, 4});
  input_.BeginFrame();
  EXPECT_EQ(input_.mouse_delta(), Vec2(3, 4));
  move({11, 21}, {1, 1});
  ASSERT_EQ(input_.Handle(ScrollEvent{{0, 2}}), OkStatus());
  ASSERT_EQ(input_.Handle(ScrollEvent{{0, 1}}), OkStatus());
  input_.BeginFixedStep();
  EXPECT_EQ(input_.mouse_position(), Vec2(11, 21));
  EXPECT_EQ(input_.mouse_delta(), Vec2(4, 5));
  EXPECT_EQ(input_.scroll(), Vec2(0, 3));
  input_.BeginFixedStep();
  EXPECT_EQ(input_.mouse_delta(), Vec2(0, 0));
  input_.BeginFrame();
  EXPECT_EQ(input_.mouse_delta(), Vec2(1, 1));
  EXPECT_EQ(input_.scroll(), Vec2(0, 3));
}

TEST_F(InputTest, LosingTheFocusReleasesButtons) {
  Press(Button::kSpace);
  Press(Button::kA);
  Tilt(GamepadAxis::kRightTrigger, 1);
  ASSERT_EQ(input_.Handle(ActionEvent{"fire", true}), OkStatus());
  input_.BeginFixedStep();
  ASSERT_EQ(input_.Handle(FocusLostEvent()), OkStatus());
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "--r");
  EXPECT_FALSE(input_.IsButtonDown(Button::kA));
  EXPECT_EQ(*input_.Axis("gas"), 0);
  // An agent does not need the window to be in front.
  EXPECT_EQ(State("fire"), "d--");
}

TEST_F(InputTest, AgentsPressActionsDirectly) {
  ASSERT_EQ(input_.Handle(ActionEvent{"jump", true}), OkStatus());
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "dp-");
  // Independent of the buttons.
  Press(Button::kSpace);
  Release(Button::kSpace);
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "d--");
  ASSERT_EQ(input_.Handle(ActionEvent{"jump", false}), OkStatus());
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "--r");

  ASSERT_EQ(input_.Handle(AxisEvent{"move", 0.3f}), OkStatus());
  EXPECT_FLOAT_EQ(*input_.Axis("move"), 0.3f);
  ASSERT_EQ(input_.Handle(AxisEvent{"move", 0}), OkStatus());
  EXPECT_EQ(*input_.Axis("move"), 0);
}

TEST_F(InputTest, AnotherMapKeepsWhatIsHeld) {
  Press(Button::kSpace);
  Press(Button::kE);
  ASSERT_EQ(input_.Handle(ActionEvent{"fire", true}), OkStatus());
  input_.BeginFixedStep();
  input_.SetMap(
      {.actions = {
           {"jump", {Button::kSpace}}, {"fire", {}}, {"use", {Button::kE}}}});
  input_.BeginFixedStep();
  EXPECT_EQ(State("jump"), "d--");
  EXPECT_EQ(State("fire"), "d--");
  EXPECT_EQ(State("use"), "d--");
  EXPECT_FALSE(input_.Axis("move").ok());
}

TEST_F(InputTest, ExplainsMistakes) {
  EXPECT_THAT(input_.IsDown("jmup").status().message(), HasSubstr("jmup"));
  EXPECT_FALSE(input_.IsPressed("move").ok());
  EXPECT_FALSE(input_.IsReleased("").ok());
  EXPECT_FALSE(input_.Axis("jump").ok());
  EXPECT_FALSE(input_.Handle(ActionEvent{"nothing", true}).ok());
  EXPECT_FALSE(input_.Handle(AxisEvent{"nothing", 1}).ok());
  const float nan = std::numeric_limits<float>::quiet_NaN();
  EXPECT_FALSE(input_.Handle(AxisEvent{"move", nan}).ok());
  EXPECT_FALSE(input_.Handle(GamepadAxisEvent{GamepadAxis::kLeftX, nan}).ok());
  EXPECT_FALSE(input_.Handle(MouseMoveEvent{{nan, 0}, {0, 0}}).ok());
  EXPECT_FALSE(input_.Handle(ScrollEvent{{0, nan}}).ok());
  EXPECT_EQ(*input_.Axis("move"), 0);
}

// ---- Names and files -------------------------------------------------------

TEST(InputNamesTest, LeadBack) {
  std::set<std::string_view> names;
  for (size_t i = 0; i < kButtonCount; ++i) {
    const auto button = static_cast<Button>(i);
    EXPECT_EQ(*FindButton(ButtonName(button)), button);
    names.insert(ButtonName(button));
  }
  EXPECT_EQ(names.size(), kButtonCount);
  for (size_t i = 0; i < kGamepadAxisCount; ++i) {
    const auto axis = static_cast<GamepadAxis>(i);
    EXPECT_EQ(*FindGamepadAxis(GamepadAxisName(axis)), axis);
  }
  EXPECT_EQ(ButtonName(Button::k0), "0");
  EXPECT_EQ(ButtonName(Button::kGamepadLeft), "GamepadLeft");
  EXPECT_FALSE(FindButton("w").ok());
}

StatusOr<InputMap> Read(std::string_view text) {
  MO_ASSIGN_OR_RETURN(const Json json, ParseJson(text));
  return ReadInputMap(json);
}

TEST(InputButtonTest, IsPressedOnce) {
  Input input;
  ASSERT_EQ(input.Handle(ButtonEvent{.button = Button::kA, .down = true}),
            OkStatus());
  EXPECT_FALSE(input.IsButtonPressed(Button::kA));
  input.BeginFixedStep();
  EXPECT_TRUE(input.IsButtonPressed(Button::kA));
  input.BeginFixedStep();
  EXPECT_FALSE(input.IsButtonPressed(Button::kA));
  EXPECT_TRUE(input.IsButtonDown(Button::kA));
  input.BeginFrame();
  EXPECT_TRUE(input.IsButtonPressed(Button::kA));
}

TEST(InputMapTest, SurvivesSaving) {
  const StatusOr<InputMap> map = Read(R"({
      "actions": {"jump": ["Space", "GamepadA"], "nothing": []},
      "axes": {"x": {"negative": ["A"], "positive": ["D"],
                     "analog": ["GamepadLeftX"]}},
      "dead_zone": 0.25})");
  ASSERT_TRUE(map.ok()) << map.status();
  EXPECT_EQ(map->actions.at("jump").at(1), Button::kGamepadA);
  EXPECT_EQ(map->axes.at("x").analog.at(0), GamepadAxis::kLeftX);
  EXPECT_EQ(map->dead_zone, 0.25f);
  EXPECT_EQ(*ReadInputMap(WriteInputMap(*map)), *map);
  EXPECT_EQ(*Read("{}"), InputMap());
}

TEST(InputMapTest, SaysWhatIsWrong) {
  const auto message = [](std::string_view text) {
    const StatusOr<InputMap> map = Read(text);
    return map.ok() ? "" : map.status().message();
  };
  EXPECT_THAT(
      message(R"({"actions": {"jump": ["Spcae"]}})"),
      HasSubstr("action \"jump\": there is no key or button \"Spcae\"; did "
                "you mean \"Space\"?"));
  EXPECT_THAT(message(R"({"axes": {"x": {"analog": ["A"]}}})"),
              HasSubstr("axis \"x\": there is no gamepad axis"));
  EXPECT_THAT(message(R"({"axes": {"x": {"up": ["A"]}}})"),
              HasSubstr("unknown field \"up\""));
  EXPECT_THAT(message(R"({"action": {}})"), HasSubstr("unknown field"));
  for (const char* const wrong :
       {"[]", R"({"actions": []})", R"({"actions": {"a": "Space"}})",
        R"({"actions": {"a": [1]}})", R"({"axes": 1})",
        R"({"axes": {"x": []}})", R"({"axes": {"x": {"positive": 1}}})",
        R"({"dead_zone": 1})", R"({"dead_zone": -0.1})",
        R"({"dead_zone": 1e300})", R"({"dead_zone": "0"})"}) {
    EXPECT_THAT(message(wrong), HasSubstr("input")) << wrong;
  }
}

}  // namespace
}  // namespace moengine
