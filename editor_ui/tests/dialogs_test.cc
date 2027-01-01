#include "dialogs.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <imgui.h>

#include <chrono>
#include <filesystem>
#include <string>

#include "moengine/core/file_system.h"
#include "moengine/editor/project.h"
#include "moengine/editor/recovery.h"
#include "moengine/scene/scene_file.h"
#include "ui_test.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

constexpr const char* kMain = "scenes/main.scene.json";

class DialogsTest : public EditorUiTest {
 protected:
  void SetUp() override {
    EditorUiTest::SetUp();
    Run("scene.save", Json::object());
    Run("scene.create", {{"path", "scenes/other.scene.json"}});
    Run("scene.open", {{"path", kMain}});
    Frames(3);
  }

  void Choose(std::string_view menu, std::string_view item) {
    Click(menu);
    Click(item);
  }
  const std::string& Open() { return editor_.session()->scene_path(); }
  std::string Text(const std::filesystem::path& path) {
    const std::u8string text = path.generic_u8string();
    return {text.begin(), text.end()};
  }
};

TEST_F(DialogsTest, OpensScenes) {
  Choose("File", "Open scene");
  Click("scenes/other.scene.json");
  EXPECT_EQ(Open(), "scenes/other.scene.json");
  EXPECT_FALSE(ui_.parts().dialogs.is_open());
  EXPECT_FALSE(ImGui::IsPopupOpen(
      "", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel));
  // The rest of the window can be used again.
  Click("Create");
  EXPECT_THAT(Names(), ElementsAre("Entity"));
}

TEST_F(DialogsTest, CreatesScenes) {
  Choose("File", "New scene");
  Type(U"level");
  Press(Button::kEnter);
  Frames(3);
  EXPECT_EQ(Open(), "scenes/level.scene.json");
  // It exists now. The dialog stays, so that the name can be changed.
  Choose("File", "New scene");
  Type(U"level");
  Press(Button::kEnter);
  Frames(3);
  EXPECT_THAT(ui_.parts().commands.error(), HasSubstr("already exists"));
  EXPECT_TRUE(ui_.parts().dialogs.is_open());
  Type(U"2");
  Click("Create");
  Press(Button::kEscape);
  EXPECT_FALSE(ui_.parts().dialogs.is_open());
}

TEST_F(DialogsTest, AsksWhatToDoWithChanges) {
  Create("new");
  Choose("File", "Open scene");
  ASSERT_TRUE(IsShown("Do not save"));
  Click("Cancel");
  EXPECT_FALSE(IsShown("Do not save"));
  EXPECT_EQ(Open(), kMain);
  EXPECT_TRUE(editor_.session()->is_modified());

  Choose("File", "Open scene");
  Click("Do not save");
  Click(kMain);
  EXPECT_THAT(Names(), IsEmpty());
  EXPECT_FALSE(editor_.session()->is_modified());

  Create("new");
  Choose("File", "Open scene");
  Click("Save");
  Click("scenes/other.scene.json");
  EXPECT_EQ(Open(), "scenes/other.scene.json");
  Run("scene.open", {{"path", kMain}});
  EXPECT_THAT(Names(), ElementsAre("new"));
}

TEST_F(DialogsTest, KeepsWhatOthersChangeMeanwhile) {
  Choose("File", "Open scene");
  Create("from an agent");
  Click("scenes/other.scene.json");
  EXPECT_EQ(Open(), kMain);
  EXPECT_THAT(Names(), ElementsAre("from an agent"));
  EXPECT_THAT(ui_.parts().commands.error(), HasSubstr("not saved"));
}

TEST_F(DialogsTest, SavesAs) {
  Create("new");
  Choose("File", "Save as");
  Hold(CommandKey());
  Press(Button::kA);
  Hold(CommandKey(), false);
  Type(U"scenes/other.scene.json");
  Press(Button::kEnter);
  Frames(3);
  EXPECT_EQ(Open(), kMain);
  EXPECT_THAT(ui_.parts().commands.error(), HasSubstr("already exists"));
  Click("Replace a file that exists");
  Click("Save");
  EXPECT_EQ(Open(), "scenes/other.scene.json");
  EXPECT_FALSE(editor_.session()->is_modified());
}

TEST_F(DialogsTest, ClosesOnlyWhenNothingIsLost) {
  Create("new");
  ui_.RequestClose();
  Frames(3);
  EXPECT_FALSE(ui_.should_close());
  Click("Cancel");
  EXPECT_FALSE(ui_.should_close());

  // Another program has changed the file, so that saving fails.
  const Json text = *ParseJson(*editor_.project()->files().ReadFile(kMain));
  ASSERT_EQ(editor_.project()->files().WriteFile(kMain, text.dump() + "\n\n"),
            OkStatus());
  ui_.RequestClose();
  Frames(3);
  Click("Save");
  EXPECT_FALSE(ui_.should_close());
  EXPECT_THAT(ui_.parts().commands.error(), HasSubstr("another program"));
  Click("Do not save");
  EXPECT_TRUE(ui_.should_close());
}

TEST_F(DialogsTest, ClosesAtOnceWithoutChanges) {
  ui_.RequestClose();
  Frames(1);
  EXPECT_TRUE(ui_.should_close());
}

TEST_F(DialogsTest, SavesBeforeItCloses) {
  Create("new");
  ui_.RequestClose();
  Frames(3);
  Click("Save");
  EXPECT_TRUE(ui_.should_close());
  EXPECT_FALSE(editor_.session()->is_modified());
}

TEST_F(DialogsTest, OffersWhatWasNotSaved) {
  Run("project.create",
      {{"directory", Text(directory_.path() / "second")}, {"name", "Second"}});
  const FileSystem files = editor_.project()->files();
  Scene lost(editor_.session()->components());
  for (const char* const name : {"old", "latest"}) {
    lost.Create(name);
    const RecoveryCopy copy = {
        .id = Uuid::Random(),
        .scene = kMain,
        .time = std::chrono::sys_seconds(std::chrono::days(lost.size())),
        .text = *WriteScene(lost)};
    ASSERT_EQ(WriteRecoveryCopy(files, copy), OkStatus());
  }
  Frames(3);
  ASSERT_TRUE(ui_.parts().dialogs.is_open());
  Click("Delete");
  EXPECT_THAT(*ListRecoveryCopies(files), SizeIs(1));
  ASSERT_TRUE(ui_.parts().dialogs.is_open());
  Click("Restore");
  EXPECT_FALSE(ui_.parts().dialogs.is_open());
  EXPECT_THAT(Names(), ElementsAre("old"));
  EXPECT_TRUE(editor_.session()->is_modified());
}

TEST_F(DialogsTest, AsksForRecoveryOnce) {
  Run("project.create",
      {{"directory", Text(directory_.path() / "second")}, {"name", "Second"}});
  const FileSystem files = editor_.project()->files();
  ASSERT_EQ(WriteRecoveryCopy(files, {.id = Uuid::Random()}), OkStatus());
  Frames(3);
  Click("Later");
  Frames(3);
  EXPECT_FALSE(ui_.parts().dialogs.is_open());
  EXPECT_THAT(*ListRecoveryCopies(files), SizeIs(1));
}

TEST_F(DialogsTest, OpensDroppedProjects) {
  const std::filesystem::path first = editor_.project()->files().root();
  Run("project.create",
      {{"directory", Text(directory_.path() / "second")}, {"name", "Second"}});
  Create("new");
  ui_.Drop(first);
  Frames(3);
  Click("Do not save");
  EXPECT_EQ(editor_.project()->settings().name, "Test");
}

TEST_F(DialogsTest, ExportsTheGame) {
  Create("new");
  Choose("File", "Export game");
  ASSERT_TRUE(IsShown("Save and export"));
  Click("Save and export");
  Frames(5);
  EXPECT_EQ(ui_.parts().commands.error(), "");
  EXPECT_FALSE(editor_.session()->is_modified());
  EXPECT_TRUE(IsShown("Exported to"));
  EXPECT_TRUE(
      std::filesystem::exists(editor_.project()->files().root() / "export"));
  // Nothing has to be saved now.
  EXPECT_TRUE(IsShown("Export"));
  Click("Close");
  EXPECT_FALSE(ui_.parts().dialogs.is_open());
}

TEST_F(DialogsTest, SaysWhyItCannotExport) {
  Run("project.set_settings",
      {{"settings", {{"start_scene", "gone.scene.json"}}}});
  Choose("File", "Export game");
  Click("Export");
  Frames(5);
  EXPECT_THAT(ui_.parts().commands.error(), HasSubstr("the start scene"));
  EXPECT_FALSE(IsShown("Exported to"));
  EXPECT_TRUE(IsShown("Export"));  // To try again.
}

TEST_F(DialogsTest, PassesOnHowToSign) {
  Choose("File", "Export game");
  Click("Signing");
  Click("Notary profile");
  Type(U"me");
  Click("Export");
  Frames(5);
  EXPECT_THAT(ui_.parts().commands.error(),
              HasSubstr("signed with a certificate"));
}

// Without a project.
class StartTest : public EditorUiTest {
 protected:
  void SetUp() override {
    ui_.parts().host.RecordItems(true);
    Frames(4);
  }
};

TEST_F(StartTest, CreatesAProject) {
  ASSERT_TRUE(IsShown("Create project"));
  EXPECT_FALSE(IsShown("Cancel"));
  Press(Button::kEscape);
  Click("Directory");
  Type(U"relative");
  Click("Open project");
  EXPECT_THAT(ui_.parts().commands.error(), HasSubstr("absolute"));

  Click("Directory");
  Hold(CommandKey());
  Press(Button::kA);
  Hold(CommandKey(), false);
  const std::u32string path = (directory_.path() / "new").generic_u32string();
  Type(path);
  Click("Name");
  Type(U"Game");
  Click("Create project");
  ASSERT_TRUE(editor_.project());
  EXPECT_EQ(editor_.project()->settings().name, "Game");
  EXPECT_FALSE(ui_.parts().dialogs.is_open());
  EXPECT_TRUE(IsShown("Play"));
}

}  // namespace
}  // namespace moengine
