// Makes a game with nothing but the mouse and the keyboard.

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <imgui.h>

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

#include "moengine/editor/play_mode.h"
#include "moengine/editor/project.h"
#include "moengine/renderer/components.h"
#include "moengine/runtime/game.h"
#include "moengine/scene/scene_file.h"
#include "ui_test.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::IsEmpty;
using testing::SizeIs;

class ByHandTest : public EditorUiTest {
 protected:
  void SetUp() override {
    ui_.parts().host.RecordItems(true);
    Frames(4);
  }
  void AddComponent(std::u32string_view search, std::string_view name) {
    Click("Add component");
    Type(search);
    Click(name);
  }
};

TEST_F(ByHandTest, FromNothingToPlaying) {
  Click("Directory");
  Type((directory_.path() / "game").generic_u32string());
  Click("Name");
  Type(U"Falling");
  Click("Create project");
  ASSERT_TRUE(editor_.project());

  Click("File");
  Click("New scene");
  Type(U"level");
  Press(Button::kEnter);
  Frames(3);
  ASSERT_EQ(editor_.session()->scene_path(), "scenes/level.scene.json");
  ASSERT_THAT(Names(), IsEmpty());

  Click("Create");
  AddComponent(U"camera", "Camera");
  // A model from another program.
  ui_.Drop(std::filesystem::path(MOENGINE_SHOWCASE_DIRECTORY) /
           "assets/models/shapes.gltf");
  ImGui::SetWindowFocus("Assets");
  Frames(3);
  Click("models/shapes.gltf#mesh/Cube");
  Click("Add to scene");
  Click("MeshRenderer");  // Folds it, to have room below.
  AddComponent(U"boxc", "BoxCollider");
  AddComponent(U"rigid", "RigidBody");
  EXPECT_THAT(ui_.parts().commands.error(), IsEmpty());
  ASSERT_THAT(Names(), ElementsAre("Entity", "Cube"));
  Hold(CommandKey());
  Press(Button::kS);
  Hold(CommandKey(), false);
  EXPECT_FALSE(editor_.session()->is_modified());

  const std::string edited = *WriteScene(scene());
  const EntityId cube = scene().Id(scene().Roots()[1]);
  Click("Play");
  Frames(30);
  ASSERT_TRUE(editor_.play()->game());
  const Scene& game = editor_.play()->game()->engine().scene();
  const StatusOr<Entity> falling = game.FindById(cube);
  ASSERT_TRUE(falling.ok());
  EXPECT_LT(game.TryGet<Transform>(*falling)->position.y, -0.1f);
  // It is seen, too.
  const RenderScene picture = editor_.play()->GamePicture();
  EXPECT_TRUE(picture.camera);
  EXPECT_THAT(picture.objects, SizeIs(1));
  Click("Stop");
  EXPECT_FALSE(editor_.play()->game());
  EXPECT_EQ(*WriteScene(scene()), edited);
}

}  // namespace
}  // namespace moengine
