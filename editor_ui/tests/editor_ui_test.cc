#include "moengine/editor_ui/editor_ui.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/log.h"
#include "moengine/scene/components.h"
#include "ui_test.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;

TEST_F(EditorUiTest, CreatesAndDeletesEntities) {
  Click("Create");
  EXPECT_THAT(Names(), ElementsAre("Entity"));
  EXPECT_EQ(editor_.session()->undo_steps().back().author, "person");
  // It is selected.
  EXPECT_TRUE(IsShown("Transform"));
  Press(Button::kDelete);
  EXPECT_THAT(Names(), IsEmpty());
  EXPECT_FALSE(IsShown("Transform"));
  Frames();
  EXPECT_THAT(ui_.parts().selection.ids(), IsEmpty());

  Hold(CommandKey());
  Press(Button::kZ);
  EXPECT_THAT(Names(), ElementsAre("Entity"));
  Hold(Button::kLeftShift);
  Press(Button::kZ);
  EXPECT_THAT(Names(), IsEmpty());
}

TEST_F(EditorUiTest, SelectsLikeEveryList) {
  const EntityId a = Create("a");
  const EntityId b = Create("b");
  const EntityId c = Create("c");
  Frames(2);
  const auto selected = [&] {
    const auto ids = ui_.parts().selection.ids();
    return std::vector<EntityId>(ids.begin(), ids.end());
  };
  Click("a");
  EXPECT_THAT(selected(), ElementsAre(a));
  Click("c");
  EXPECT_THAT(selected(), ElementsAre(c));
  Hold(CommandKey());
  Click("a");
  EXPECT_THAT(selected(), ElementsAre(c, a));
  Click("c");
  EXPECT_THAT(selected(), ElementsAre(a));
  Hold(CommandKey(), false);
  Hold(Button::kLeftShift);
  Click("c");
  EXPECT_THAT(selected(), ElementsAre(b, c, a));
  Hold(Button::kLeftShift, false);
  // Upwards.
  Click("c");
  Hold(Button::kLeftShift);
  Click("b");
  EXPECT_THAT(selected(), ElementsAre(b, c));
  Hold(Button::kLeftShift, false);
  Click("space");
  EXPECT_THAT(selected(), IsEmpty());
}

TEST_F(EditorUiTest, DuplicatesAndDeletesTogether) {
  const EntityId a = Create("a");
  Create("below", a);
  Create("b");
  Frames(2);
  Click("a");
  Hold(CommandKey());
  Click("b");
  const size_t before = Steps();
  Press(Button::kD);
  Hold(CommandKey(), false);
  EXPECT_EQ(scene().size(), 6);
  EXPECT_EQ(Steps(), before + 1);
  EXPECT_EQ(ui_.parts().selection.ids().size(), 2);
  EXPECT_FALSE(ui_.parts().selection.Contains(a));
  // The copies are selected.
  Press(Button::kDelete);
  EXPECT_EQ(scene().size(), 3);
  EXPECT_EQ(Steps(), before + 2);
  // What is below another one is deleted with it.
  const EntityId below = scene().Id(scene().Children(At(a))[0]);
  ui_.parts().selection.SetAll({a, below});
  Press(Button::kDelete);
  EXPECT_THAT(Names(), ElementsAre("b"));
  EXPECT_THAT(ui_.parts().commands.error(), IsEmpty());
}

TEST_F(EditorUiTest, MovesEntitiesByDragging) {
  const EntityId a = Create("a");
  const EntityId b = Create("b");
  Create("c");
  Frames(2);
  Drag(MiddleOf("b"), MiddleOf("a"));
  Frames(2);
  EXPECT_EQ(scene().Parent(At(b)), At(a));
  EXPECT_THAT(ui_.parts().selection.ids(), IsEmpty());
  // The parent was opened.
  ASSERT_TRUE(IsShown("b"));
  // Back to the top.
  Drag(MiddleOf("b"), MiddleOf("space"));
  Frames(2);
  EXPECT_EQ(scene().Parent(At(b)), kNullEntity);

  // All that are selected.
  Click("b");
  Hold(CommandKey());
  Click("c");
  Hold(CommandKey(), false);
  const size_t before = Steps();
  Drag(MiddleOf("c"), MiddleOf("a"));
  EXPECT_EQ(scene().Children(At(a)).size(), 2);
  EXPECT_EQ(Steps(), before + 1);
  // Not into itself.
  Drag(MiddleOf("a"), MiddleOf("c"));
  EXPECT_EQ(scene().Parent(At(a)), kNullEntity);
  EXPECT_THAT(ui_.parts().commands.error(), testing::Not(IsEmpty()));
}

TEST_F(EditorUiTest, FindsEntitiesByName) {
  const EntityId a = Create("Tree");
  Create("Apple", a);
  Create("Stone");
  Frames(2);
  EXPECT_FALSE(IsShown("Apple"));
  Click("##search");
  Type(U"APP");
  EXPECT_TRUE(IsShown("Apple"));
  EXPECT_FALSE(IsShown("Stone"));
}

TEST_F(EditorUiTest, EditsFields) {
  const EntityId id = Create("lamp");
  Run("component.add",
      {{"entity", id.ToString()}, {"component", "PointLight"}});
  Frames(2);
  Click("lamp");
  const auto light = [&] { return *scene().TryGet<PointLight>(At(id)); };
  const float before = light().range;
  const size_t steps = Steps();
  // A drag is one step, though the scene follows at once.
  const Vec2 field = MiddleOf("Range");
  MoveTo(field);
  Hold(Button::kMouseLeft);
  MoveTo(field + Vec2(20, 0));
  const float middle = light().range;
  EXPECT_GT(middle, before);
  MoveTo(field + Vec2(40, 0));
  EXPECT_GT(light().range, middle);
  Hold(Button::kMouseLeft, false);
  WaitForNextClick();
  EXPECT_EQ(Steps(), steps + 1);
  // The next one is another.
  Drag(field, field + Vec2(20, 0));
  EXPECT_EQ(Steps(), steps + 2);
  Run("edit.undo", Json::object());
  Run("edit.undo", Json::object());
  EXPECT_EQ(light().range, before);

  const bool shadows = light().cast_shadows;
  Click("Cast shadows");
  EXPECT_EQ(light().cast_shadows, !shadows);
}

TEST_F(EditorUiTest, ShowsAnglesInDegrees) {
  const EntityId id = Create("lamp");
  Run("component.add", {{"entity", id.ToString()}, {"component", "SpotLight"}});
  Frames(2);
  Click("lamp");
  // A double click opens the field for typing.
  MoveTo(MiddleOf("Outer angle"));
  Press(Button::kMouseLeft);
  Press(Button::kMouseLeft);
  Type(U"45");
  Press(Button::kEnter);
  EXPECT_NEAR(scene().TryGet<SpotLight>(At(id))->outer_angle,
              glm::radians(45.0f), 1e-5f);
  EXPECT_THAT(ui_.parts().commands.error(), IsEmpty());
}

TEST_F(EditorUiTest, KeepsTheAnglesOfARotation) {
  const EntityId id = Create("a");
  Frames(2);
  Click("a");
  // Pitch, the first number below those of the position. Dragged far beyond 90
  // degrees, where another set of angles means the same.
  const auto& items = ui_.parts().host.items();
  const auto header =
      std::ranges::find(items, "Transform", &ImGuiHost::Item::label);
  ASSERT_GE(items.end() - header, 5);
  const ImGuiHost::Item pitch = *(header + 4);
  ASSERT_GT(pitch.min.y, (header + 1)->min.y);
  const Vec2 middle = (pitch.min + pitch.max) * 0.5f;
  Drag(middle, middle + Vec2(300, 0));
  const Quat rotation = scene().TryGet<Transform>(At(id))->rotation;
  EXPECT_GT(2 * std::acos(rotation.w), 2);
  EXPECT_NEAR(rotation.y, 0, 1e-5f);
  EXPECT_NEAR(rotation.z, 0, 1e-5f);
}

TEST_F(EditorUiTest, CanShowEveryComponent) {
  const EntityId id = Create("all");
  for (const auto& [name, type] : scene().components().types().components()) {
    if (scene().HasComponent(At(id), *type)) continue;
    // Some exclude each other.
    const auto ignored =
        editor_.Run("component.add",
                    {{"entity", id.ToString()}, {"component", name}}, "test");
  }
  Frames(2);
  Click("all");
  const Json before = Run("entity.get", {{"entity", id.ToString()}});
  Frames(3);
  // Looking at something does not change it.
  EXPECT_EQ(Run("entity.get", {{"entity", id.ToString()}}), before);
  EXPECT_THAT(ui_.parts().commands.error(), IsEmpty());
  EXPECT_TRUE(IsShown("MeshRenderer"));
}

// ---- Commands --------------------------------------------------------------

class UiCommandsTest : public EditorUiTest {
 protected:
  void SetIntensity(const EntityId& id, float value) {
    commands_.PostLive("key", "component.set",
                       {{"entity", id.ToString()},
                        {"component", "PointLight"},
                        {"fields", {{"intensity", value}}}});
    commands_.RunPosted();
  }
  EntityId CreateLamp() {
    const EntityId id = Create("lamp");
    Run("component.add",
        {{"entity", id.ToString()}, {"component", "PointLight"}});
    return id;
  }
  float Intensity(const EntityId& id) {
    return scene().TryGet<PointLight>(At(id))->intensity;
  }

  UiCommands commands_{
      editor_, [this](std::string_view command, const Json& parameters) {
        return editor_.Run(command, parameters, "person");
      }};
};

TEST_F(UiCommandsTest, ALiveEditIsOneStep) {
  const EntityId id = CreateLamp();
  const float original = Intensity(id);
  const size_t steps = Steps();
  SetIntensity(id, 5);
  SetIntensity(id, 6);
  SetIntensity(id, 7);
  EXPECT_EQ(Intensity(id), 7);
  EXPECT_EQ(Steps(), steps + 1);
  // Also after going back to the start.
  SetIntensity(id, original);
  EXPECT_EQ(Steps(), steps + 1);
  SetIntensity(id, 8);
  EXPECT_EQ(Steps(), steps + 1);
  commands_.EndLive();
  SetIntensity(id, 9);
  EXPECT_EQ(Steps(), steps + 2);
}

TEST_F(UiCommandsTest, FailedLiveEditsKeepTheLastValue) {
  const EntityId id = CreateLamp();
  const size_t steps = Steps();
  SetIntensity(id, 5);
  SetIntensity(id, -1);
  EXPECT_THAT(commands_.error(), HasSubstr("intensity"));
  EXPECT_EQ(Intensity(id), 5);
  EXPECT_EQ(Steps(), steps + 1);
  SetIntensity(id, 6);
  EXPECT_THAT(commands_.error(), IsEmpty());
  EXPECT_EQ(Steps(), steps + 1);
}

TEST_F(UiCommandsTest, LiveEditsKeepWhatOthersDid) {
  const EntityId id = CreateLamp();
  SetIntensity(id, 5);
  Create("from an agent");
  const size_t steps = Steps();
  SetIntensity(id, 6);
  EXPECT_THAT(Names(), testing::Contains("from an agent"));
  EXPECT_EQ(Steps(), steps + 1);
}

TEST_F(EditorUiTest, EditsAllThatAreSelected) {
  const EntityId a = Create("a");
  const EntityId b = Create("b");
  const EntityId c = Create("c");
  for (const EntityId& id : {a, b}) {
    Run("component.add",
        {{"entity", id.ToString()}, {"component", "PointLight"}});
  }
  Frames(2);
  Click("c");
  Hold(CommandKey());
  Click("a");
  Click("b");
  Hold(CommandKey(), false);
  const size_t steps = Steps();
  Click("Cast shadows");
  EXPECT_EQ(Steps(), steps + 1);
  EXPECT_EQ(scene().TryGet<PointLight>(At(a))->cast_shadows,
            scene().TryGet<PointLight>(At(b))->cast_shadows);
  EXPECT_NE(scene().TryGet<PointLight>(At(a))->cast_shadows,
            PointLight().cast_shadows);
  EXPECT_FALSE(scene().TryGet<PointLight>(At(c)));
}

TEST_F(EditorUiTest, EditsNames) {
  Create("old");
  Frames(2);
  Click("old");
  // The first one is the component.
  const auto& items = ui_.parts().host.items();
  const auto field = std::ranges::find(items.rbegin(), items.rend(), "Name",
                                       &ImGuiHost::Item::label);
  ASSERT_NE(field, items.rend());
  const size_t steps = Steps();
  ClickAt((field->min + field->max) * 0.5f);
  Hold(CommandKey());
  Press(Button::kA);
  Hold(CommandKey(), false);
  Type(U"newx");
  // This is for the text, not for the entity.
  Press(Button::kBackspace);
  Press(Button::kEnter);
  EXPECT_THAT(Names(), ElementsAre("new"));
  EXPECT_EQ(Steps(), steps + 1);
}

TEST_F(EditorUiTest, AddsAndRemovesComponents) {
  const EntityId id = Create("a");
  Frames(2);
  Click("a");
  Click("Add component");
  Type(U"pointl");
  Click("PointLight");
  EXPECT_TRUE(scene().TryGet<PointLight>(At(id)));
  EXPECT_TRUE(IsShown("PointLight"));
  // The cross at the right.
  const ImGuiHost::Item header = *Find("PointLight");
  ClickAt({header.max.x - 10, (header.min.y + header.max.y) / 2});
  EXPECT_FALSE(scene().TryGet<PointLight>(At(id)));
}

TEST_F(EditorUiTest, ShowsErrorsAndTheLog) {
  logger_.AddSink(std::shared_ptr<LogSink>(&log_, [](LogSink*) {}));
  logger_.Warning("test", "Something is odd", {{"what", "this"}});
  logger_.Debug("test", "Too much detail");
  Frames(2);
  EXPECT_TRUE(IsShown("[test] Something is odd what=this"));
  EXPECT_FALSE(IsShown("[test] Too much detail"));
  // ImGui does not tell the name of this one, which comes after a button.
  const ImGuiHost::Item level = *(Find("Clear") + 1);
  const Vec2 level_middle = (level.min + level.max) * 0.5f;
  ClickAt(level_middle);
  Click("Errors");
  EXPECT_FALSE(IsShown("[test] Something is odd what=this"));
  ClickAt(level_middle);
  Click("Everything");
  EXPECT_TRUE(IsShown("[test] Something is odd what=this"));
  Click("Clear");
  EXPECT_FALSE(IsShown("[test] Something is odd what=this"));
}

TEST_F(EditorUiTest, SavesTheScene) {
  Click("Create");
  EXPECT_TRUE(editor_.session()->is_modified());
  Hold(CommandKey());
  Press(Button::kS);
  EXPECT_FALSE(editor_.session()->is_modified());
}

}  // namespace
}  // namespace moengine
