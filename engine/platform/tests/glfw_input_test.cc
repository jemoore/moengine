#include "glfw_input.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <set>
#include <string>
#include <variant>
#include <vector>

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::IsEmpty;

TEST(GlfwInputTest, FindsEveryKeyAndMouseButtonOnce) {
  std::set<Button> found;
  for (int key = -1; key <= GLFW_KEY_LAST + 1; ++key) {
    if (const auto button = ButtonFromGlfwKey(key)) {
      EXPECT_TRUE(found.insert(*button).second) << key;
    }
  }
  EXPECT_EQ(found.size(), static_cast<size_t>(Button::kMouseLeft));
  EXPECT_EQ(ButtonFromGlfwKey(GLFW_KEY_W), Button::kW);
  EXPECT_EQ(ButtonFromGlfwKey(GLFW_KEY_9), Button::k9);
  EXPECT_EQ(ButtonFromGlfwKey(GLFW_KEY_F12), Button::kF12);
  EXPECT_EQ(ButtonFromGlfwKey(GLFW_KEY_KP_7), Button::kKeypad7);
  EXPECT_EQ(ButtonFromGlfwKey(GLFW_KEY_LEFT), Button::kLeft);
  EXPECT_EQ(ButtonFromGlfwKey(GLFW_KEY_UNKNOWN), std::nullopt);

  EXPECT_EQ(ButtonFromGlfwMouseButton(GLFW_MOUSE_BUTTON_LEFT),
            Button::kMouseLeft);
  EXPECT_EQ(ButtonFromGlfwMouseButton(GLFW_MOUSE_BUTTON_RIGHT),
            Button::kMouseRight);
  EXPECT_EQ(ButtonFromGlfwMouseButton(GLFW_MOUSE_BUTTON_5), Button::kMouse5);
  EXPECT_EQ(ButtonFromGlfwMouseButton(GLFW_MOUSE_BUTTON_8), std::nullopt);
}

GLFWgamepadstate Resting() {
  GLFWgamepadstate state = {};
  state.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = -1;
  state.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = -1;
  return state;
}

// The events as text, such as "GamepadA down" or "GamepadLeftX 0.5".
std::vector<std::string> Update(GamepadReader& reader,
                                const std::vector<GLFWgamepadstate>& pads) {
  std::vector<InputEvent> events;
  reader.Update(pads, events);
  std::vector<std::string> result;
  for (const InputEvent& event : events) {
    if (const auto* const button = std::get_if<ButtonEvent>(&event)) {
      result.push_back(std::string(ButtonName(button->button)) +
                       (button->down ? " down" : " up"));
    } else {
      const auto& axis = std::get<GamepadAxisEvent>(event);
      result.push_back(std::string(GamepadAxisName(axis.axis)) + " " +
                       testing::PrintToString(axis.value));
    }
  }
  return result;
}

TEST(GamepadReaderTest, ReportsOnlyChanges) {
  GamepadReader reader;
  GLFWgamepadstate pad = Resting();
  EXPECT_THAT(Update(reader, {pad}), IsEmpty());
  pad.buttons[GLFW_GAMEPAD_BUTTON_DPAD_LEFT] = GLFW_PRESS;
  pad.axes[GLFW_GAMEPAD_AXIS_LEFT_Y] = -0.5f;
  pad.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = 0;
  EXPECT_THAT(Update(reader, {pad}),
              ElementsAre("GamepadLeft down", "GamepadLeftY 0.5",
                          "GamepadRightTrigger 0.5"));
  EXPECT_THAT(Update(reader, {pad}), IsEmpty());
  // Pulled out.
  EXPECT_THAT(
      Update(reader, {}),
      ElementsAre("GamepadLeft up", "GamepadLeftY 0", "GamepadRightTrigger 0"));
}

TEST(GamepadReaderTest, SeveralGamepadsActAsOne) {
  GamepadReader reader;
  GLFWgamepadstate a = Resting();
  GLFWgamepadstate b = Resting();
  a.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_PRESS;
  b.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_PRESS;
  a.axes[GLFW_GAMEPAD_AXIS_LEFT_X] = 0.25f;
  b.axes[GLFW_GAMEPAD_AXIS_LEFT_X] = -0.5f;
  EXPECT_THAT(Update(reader, {a, b}),
              ElementsAre("GamepadA down", "GamepadLeftX -0.5"));
  a.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_RELEASE;
  EXPECT_THAT(Update(reader, {a, b}), IsEmpty());
  reader.Reset();
  EXPECT_THAT(Update(reader, {Resting()}), IsEmpty());
}

}  // namespace
}  // namespace moengine
