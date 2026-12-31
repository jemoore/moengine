#include "game_panel.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <string>
#include <string_view>

#include "moengine/runtime/game.h"
#include "ui_test.h"

namespace moengine {
namespace {

using testing::HasSubstr;
using testing::IsEmpty;

constexpr std::string_view kPlayer = R"(
local Player = {}
function Player:on_start() self.presses = 0 self.lock = false end
function Player:on_update()
  if Input.is_pressed("jump") then self.presses = self.presses + 1 end
  self.held = Input.is_down("jump")
  self.mouse = Input.mouse_position()
  if Input.is_pressed("lock") then Input.set_cursor_locked(true) end
  if Input.is_pressed("quit") then App.quit() end
end
return Player)";

// Plays a game in the window.
class GamePanelTest : public EditorUiTest {
 protected:
  void SetUp() override {
    EditorUiTest::SetUp();
    Run("project.set_settings",
        {{"settings",
          {{"input",
            {{"actions",
              {{"jump", {"Space"}}, {"lock", {"L"}}, {"quit", {"Q"}}}}}}}}});
    const Json script = Run(
        "script.write", {{"path", "scripts/player.lua"}, {"text", kPlayer}});
    Run("entity.create",
        {{"name", "player"},
         {"components",
          {{"Script", {{"scripts", {{{"script", script["script"]}}}}}}}}});
    Frames(2);
  }

  GamePanel& panel() { return ui_.parts().game; }
  Json State() { return Run("play.state", Json::object()); }
  Json Eval(const std::string& field) {
    return Run("play.eval",
               {{"code", "Scene.find(\"player\"):script(\"player\")." +
                             field}})["result"]["value"];
  }
  Vec2 Middle() { return panel().image_min() + panel().image_size() * 0.5f; }
};

TEST_F(GamePanelTest, PlaysPausesAndStops) {
  const Json before = Run("scene.tree", Json::object());
  Click("Play");
  EXPECT_TRUE(State()["is_running"]);
  EXPECT_TRUE(State()["is_real_time"]);
  const int frame = State()["frame"];
  Frames(10);
  EXPECT_GT(State()["frame"], frame + 5);

  Click("Pause");
  const int paused = State()["frame"];
  Frames(10);
  EXPECT_EQ(State()["frame"], paused);
  Click("Step");
  EXPECT_EQ(State()["frame"], paused + 1);
  Click("Resume");
  EXPECT_GT(State()["frame"], paused + 5);
  // Nothing to step while it runs.
  Click("Step");
  EXPECT_TRUE(State()["is_real_time"]);

  Click("Stop");
  EXPECT_FALSE(State()["is_running"]);
  EXPECT_EQ(Run("scene.tree", Json::object()), before);
  EXPECT_THAT(ui_.parts().commands.error(), IsEmpty());
}

TEST_F(GamePanelTest, ShowsTheGameInItsShape) {
  Run("play.start", {{"width", 400}, {"height", 800}});
  Frames(3);
  ASSERT_EQ(canvas_.views.size(), 1);  // In front of the 3D view.
  const CanvasView& view = canvas_.views[0];
  EXPECT_NEAR(static_cast<float>(view.width) / static_cast<float>(view.height),
              0.5f, 0.01f);
  // As high as there is room.
  EXPECT_GT(view.height, 400);
}

TEST_F(GamePanelTest, GivesTheInputToTheGame) {
  Click("Play");
  Press(Button::kSpace);
  EXPECT_EQ(Eval("presses"), 0);  // Not before it is clicked.
  ClickAt(Middle());
  ASSERT_TRUE(panel().has_input());
  Press(Button::kSpace);
  EXPECT_EQ(Eval("presses"), 1);
  // In the pixels of the game, which has 1280 x 720.
  EXPECT_NEAR(Eval("mouse.x").get<float>(), 640, 2);
  EXPECT_NEAR(Eval("mouse.y").get<float>(), 360, 2);
  // These would delete or stop something in the editor.
  const size_t entities = scene().size();
  ui_.parts().selection.SetAll({scene().Id(scene().Roots()[0])});
  Press(Button::kDelete);
  EXPECT_EQ(scene().size(), entities);

  Hold(Button::kSpace);
  EXPECT_EQ(Eval("held"), true);
  Hold(Button::kLeftShift);
  Press(Button::kEscape);
  Hold(Button::kLeftShift, false);
  EXPECT_FALSE(panel().has_input());
  EXPECT_EQ(Eval("held"), false);
  // The game goes on.
  EXPECT_TRUE(State()["is_real_time"]);
}

TEST_F(GamePanelTest, TakesTheInputBack) {
  Click("Play");
  ClickAt(Middle());
  ASSERT_TRUE(panel().has_input());
  // This click counts at once.
  Click("Pause");
  EXPECT_FALSE(panel().has_input());
  EXPECT_FALSE(State()["is_real_time"]);
  Click("Resume");
  ClickAt(Middle());
  ASSERT_TRUE(panel().has_input());
  ui_.Handle(FocusLostEvent());
  Frames();
  EXPECT_FALSE(panel().has_input());
  ClickAt(Middle());
  ASSERT_TRUE(panel().has_input());
  Run("play.stop", Json::object());
  Frames(2);
  EXPECT_FALSE(panel().has_input());
}

TEST_F(GamePanelTest, HidesThePointerOnlyForTheGame) {
  Click("Play");
  ClickAt(Middle());
  EXPECT_FALSE(ui_.locks_cursor());
  Press(Button::kL);
  EXPECT_TRUE(ui_.locks_cursor());
  // The pointer can be anywhere now.
  ui_.Handle(MouseMoveEvent{.position = {-500, -500}, .delta = {5, 0}});
  ui_.Handle(ButtonEvent{.button = Button::kMouseLeft, .down = true});
  EXPECT_TRUE(panel().has_input());
  Hold(Button::kMouseLeft, false);
  EXPECT_TRUE(ui_.locks_cursor());
  Hold(Button::kLeftShift);
  Press(Button::kEscape);
  EXPECT_FALSE(ui_.locks_cursor());
}

TEST_F(GamePanelTest, KnowsWhenTheGameHasQuit) {
  Click("Play");
  ClickAt(Middle());
  Press(Button::kQ);
  EXPECT_TRUE(State()["has_quit"]);
  EXPECT_FALSE(State()["is_real_time"]);
  EXPECT_FALSE(panel().has_input());
  Click("Stop");
  EXPECT_FALSE(State()["is_running"]);
}

TEST_F(GamePanelTest, HasAShortcut) {
  Hold(CommandKey());
  Press(Button::kP);
  EXPECT_TRUE(State()["is_running"]);
  Press(Button::kP);
  EXPECT_FALSE(State()["is_running"]);
  Hold(CommandKey(), false);
}

}  // namespace
}  // namespace moengine
