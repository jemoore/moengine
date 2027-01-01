#include "moengine/editor/recovery.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/file_system.h"
#include "moengine/core/json.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/command_registry.h"
#include "moengine/editor/editor_session.h"
#include "moengine/editor/scene_commands.h"
#include "moengine/runtime/game.h"
#include "moengine/scene/component_registry.h"
#include "moengine/scene/scene_file.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

constexpr const char* kMain = "scenes/main.scene.json";

class RecoveryTest : public testing::Test {
 protected:
  RecoveryTest() {
    RegisterEngineComponents(components_);
    RegisterSceneCommands(registry_);
    RegisterEditCommands(registry_);
    Start();
  }

  // As if the last editor had crashed, if there was one.
  void Start() {
    session_ = std::make_unique<EditorSession>(EditorSession::Options{
        .files = files_,
        .components = &components_,
        .read_prefab =
            [](const AssetRef&) { return Status(StatusCode::kNotFound, ""); },
        .refresh_assets = {},
        .find_asset = {}});
  }

  StatusOr<Json> Try(std::string_view command, const Json& parameters) {
    return registry_.Run(*session_, command, parameters, "test");
  }
  Json Run(std::string_view command, const Json& parameters = Json::object()) {
    const StatusOr<Json> result = Try(command, parameters);
    EXPECT_EQ(result.status(), OkStatus()) << command << parameters;
    return result.ok() ? *result : Json::object();
  }
  std::string Text() const { return *WriteScene(session_->scene()); }
  std::vector<RecoveryCopy> Copies() { return *ListRecoveryCopies(files_); }

  // Leaves a copy of the main scene, and returns its ID.
  std::string Crash() {
    Run("entity.create", {{"name", "not saved"}});
    EXPECT_EQ(session_->SaveRecoveryCopy(), OkStatus());
    Start();
    return Run("scene.state")["recovery_copies"][0]["copy"];
  }

  TempDir directory_;
  const FileSystem files_ = *FileSystem::Open(directory_.path());
  ComponentRegistry components_;
  CommandRegistry registry_;
  std::unique_ptr<EditorSession> session_;
};

TEST_F(RecoveryTest, StoresCopies) {
  EXPECT_THAT(Copies(), IsEmpty());
  using std::chrono::sys_days;
  const std::chrono::sys_seconds day =
      sys_days(std::chrono::year(2027) / 1 / 31);
  const RecoveryCopy old{.id = Uuid::Random(), .time = day, .text = "a\n\"ä"};
  const RecoveryCopy latest{.id = Uuid::Random(),
                            .scene = kMain,
                            .time = day + std::chrono::hours(12),
                            .base = "abc",
                            .text = "b"};
  ASSERT_EQ(WriteRecoveryCopy(files_, old), OkStatus());
  ASSERT_EQ(WriteRecoveryCopy(files_, latest), OkStatus());
  const std::vector<RecoveryCopy> copies = Copies();
  ASSERT_THAT(copies, SizeIs(2));
  EXPECT_EQ(copies[0].id, latest.id);
  EXPECT_EQ(copies[0].scene, kMain);
  EXPECT_EQ(copies[0].base, "abc");
  EXPECT_EQ(FormatRecoveryTime(copies[0].time), "2027-01-31T12:00:00Z");
  EXPECT_EQ(copies[1].text, old.text);
  EXPECT_EQ(copies[1].scene, "");

  ASSERT_EQ(RemoveRecoveryCopy(files_, latest.id), OkStatus());
  EXPECT_THAT(Copies(), SizeIs(1));
  EXPECT_EQ(ReadRecoveryCopy(files_, latest.id).status().code(),
            StatusCode::kNotFound);
}

TEST_F(RecoveryTest, IgnoresOtherFiles) {
  const std::string directory = ".moengine/recovery/";
  ASSERT_EQ(files_.WriteFile(directory + "notes.json", "{}"), OkStatus());
  for (const char* const text :
       {"", "[]", "{}", R"({"format": "moengine.recovery", "version": 2})",
        R"({"format": "moengine.recovery", "version": 1, "scene": 1})",
        R"({"format": "moengine.recovery", "version": 1, "scene": "",
            "base": "", "text": "", "time": -1})",
        R"({"format": "moengine.recovery", "version": 1, "scene": "",
            "base": "", "text": "", "time": 9000000000000000000})",
        R"({"format": "moengine.recovery", "version": 1, "scene": "",
            "base": "", "text": "", "time": "now"})"}) {
    const Uuid id = Uuid::Random();
    ASSERT_EQ(files_.WriteFile(directory + id.ToString() + ".json", text),
              OkStatus());
    EXPECT_FALSE(ReadRecoveryCopy(files_, id).ok()) << text;
  }
  EXPECT_THAT(Copies(), IsEmpty());
}

TEST_F(RecoveryTest, BringsBackWhatWasNotSaved) {
  Run("scene.create", {{"path", kMain}});
  Run("entity.create", {{"name", "a"}});
  const std::string expected = Text();
  ASSERT_EQ(session_->SaveRecoveryCopy(), OkStatus());
  // Its own copy is no news.
  EXPECT_THAT(Run("scene.state")["recovery_copies"], IsEmpty());

  Start();
  const Json opened = Run("scene.open", {{"path", kMain}});
  EXPECT_EQ(opened["entity_count"], 0);
  ASSERT_THAT(opened["warnings"], SizeIs(1));
  EXPECT_THAT(opened["warnings"][0].get<std::string>(),
              HasSubstr("scene.restore"));
  const Json copies = Run("scene.state")["recovery_copies"];
  ASSERT_THAT(copies, SizeIs(1));
  EXPECT_EQ(copies[0]["scene"], kMain);

  const Json restored = Run("scene.restore", {{"copy", copies[0]["copy"]}});
  EXPECT_EQ(restored["path"], kMain);
  EXPECT_THAT(restored["warnings"], IsEmpty());
  EXPECT_EQ(Text(), expected);
  EXPECT_TRUE(session_->is_modified());
  // It is still there, until the scene is saved.
  EXPECT_THAT(Copies(), SizeIs(1));
  Run("scene.save");
  EXPECT_EQ(*files_.ReadFile(kMain), expected);
  EXPECT_THAT(Copies(), IsEmpty());
}

TEST_F(RecoveryTest, CopiesAreUpToDate) {
  Run("scene.create", {{"path", kMain}});
  ASSERT_EQ(session_->SaveRecoveryCopy(), OkStatus());
  EXPECT_THAT(Copies(), IsEmpty());
  Run("entity.create", {{"name", "a"}});
  ASSERT_EQ(session_->SaveRecoveryCopy(), OkStatus());
  Run("entity.create", {{"name", "b"}});
  ASSERT_EQ(session_->SaveRecoveryCopy(), OkStatus());
  ASSERT_THAT(Copies(), SizeIs(1));
  EXPECT_EQ(Copies()[0].text, Text());
  // Nothing has changed, so nothing is written.
  ASSERT_EQ(RemoveRecoveryCopy(files_, Copies()[0].id), OkStatus());
  ASSERT_EQ(session_->SaveRecoveryCopy(), OkStatus());
  EXPECT_THAT(Copies(), IsEmpty());

  Run("edit.undo");
  ASSERT_EQ(session_->SaveRecoveryCopy(), OkStatus());
  EXPECT_THAT(Copies(), SizeIs(1));
  Run("edit.undo");
  ASSERT_EQ(session_->SaveRecoveryCopy(), OkStatus());
  EXPECT_THAT(Copies(), IsEmpty());
}

TEST_F(RecoveryTest, DiscardedChangesAreGone) {
  Run("scene.create", {{"path", kMain}});
  Run("entity.create", {{"name", "a"}});
  ASSERT_EQ(session_->SaveRecoveryCopy(), OkStatus());
  Run("scene.open", {{"path", kMain}, {"discard_changes", true}});
  EXPECT_THAT(Copies(), IsEmpty());
}

TEST_F(RecoveryTest, NewScenesHaveCopies) {
  const std::string copy = Crash();
  EXPECT_EQ(Run("scene.state")["recovery_copies"][0]["scene"], "");
  EXPECT_EQ(Run("scene.restore", {{"copy", copy}})["path"], "");
  EXPECT_EQ(session_->scene().size(), 1u);
  Run("scene.save", {{"path", kMain}});
  EXPECT_THAT(Copies(), IsEmpty());
}

TEST_F(RecoveryTest, NoticesThatTheSceneIsAnotherOne) {
  Run("scene.create", {{"path", kMain}});
  const std::string copy = Crash();
  Run("scene.open", {{"path", kMain}});
  Run("entity.create", {{"name", "later"}});
  Run("scene.save");
  const Json restored = Run("scene.restore", {{"copy", copy}});
  ASSERT_THAT(restored["warnings"], SizeIs(1));
  EXPECT_THAT(restored["warnings"][0].get<std::string>(),
              HasSubstr("overwrite"));
  EXPECT_FALSE(Try("scene.save", Json::object()).ok());
  Run("scene.save", {{"overwrite", true}});

  // If it is gone, nothing can be lost.
  const std::string second = Crash();
  ASSERT_EQ(files_.RemoveFile(kMain), OkStatus());
  EXPECT_THAT(Run("scene.restore", {{"copy", second}})["warnings"], IsEmpty());
  Run("scene.save");
}

TEST_F(RecoveryTest, RefusesToLoseChanges) {
  Run("scene.create", {{"path", kMain}});
  const std::string copy = Crash();
  Run("entity.create", {{"name", "b"}});
  ASSERT_EQ(session_->SaveRecoveryCopy(), OkStatus());
  const std::string before = Text();
  EXPECT_THAT(Try("scene.restore", {{"copy", copy}}).status().message(),
              HasSubstr("discard_changes"));
  // The copy of what is open is not for others to delete.
  for (const RecoveryCopy& own : Copies()) {
    if (own.id.ToString() == copy) continue;
    EXPECT_FALSE(Try("scene.delete_copy", {{"copy", own.id.ToString()}}).ok());
  }
  EXPECT_EQ(Text(), before);
  EXPECT_THAT(Copies(), SizeIs(2));
  Run("scene.delete_copy", {{"copy", copy}});
  EXPECT_THAT(Copies(), SizeIs(1));
  EXPECT_EQ(Try("scene.delete_copy", {{"copy", copy}}).status().code(),
            StatusCode::kNotFound);
  EXPECT_FALSE(Try("scene.restore", {{"copy", "../x"}}).ok());
}

TEST_F(RecoveryTest, WrongCopiesChangeNothing) {
  Run("scene.create", {{"path", kMain}});
  const std::string before = Text();
  const RecoveryCopy outside{
      .id = Uuid::Random(), .scene = "../a.scene.json", .text = before};
  const RecoveryCopy broken{.id = Uuid::Random(), .scene = kMain, .text = "{"};
  for (const RecoveryCopy& copy : {outside, broken}) {
    ASSERT_EQ(WriteRecoveryCopy(files_, copy), OkStatus());
    EXPECT_FALSE(Try("scene.restore", {{"copy", copy.id.ToString()}}).ok());
    EXPECT_EQ(session_->scene_path(), kMain);
    EXPECT_FALSE(session_->is_modified());
  }
  EXPECT_THAT(Copies(), SizeIs(2));
}

}  // namespace
}  // namespace moengine
