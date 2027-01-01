#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/file_system.h"
#include "moengine/core/job_system.h"
#include "moengine/core/json.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/editor.h"
#include "moengine/editor/log_history.h"
#include "moengine/runtime/game_package.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::Contains;
using testing::HasSubstr;
using testing::Not;

namespace fs = std::filesystem;

class ExportCommandsTest : public testing::Test {
 protected:
  ExportCommandsTest() {
    // Players for the other platforms, which are none.
    for (const std::string platform :
         {"windows-x64", "linux-x64", "macos-arm64"}) {
      const fs::path path = templates_.path() / platform;
      fs::create_directory(path);
      WriteRaw(
          path / "template.json",
          R"({"format": "moengine.template", "version": ")" MOENGINE_VERSION
          R"("})");
      WriteRaw(path / "moengine-player", "program");
      WriteRaw(path / "moengine-player.exe", "program for Windows");
      WriteRaw(path / "libMoltenVK.dylib", "library");
      WriteRaw(path / "THIRD_PARTY_NOTICES.md", "notices");
    }
  }

  void Open(Editor& editor) {
    Run(editor, "project.create",
        {{"directory", Utf8FromPath(project())}, {"name", "My: Game"}});
  }
  Json Run(Editor& editor, std::string_view command,
           const Json& parameters = Json::object()) {
    const StatusOr<Json> result = editor.Run(command, parameters, "test");
    EXPECT_EQ(result.status(), OkStatus()) << command << parameters;
    return result.ok() ? *result : Json::object();
  }
  std::string Fail(Editor& editor, std::string_view command,
                   const Json& parameters = Json::object()) {
    const StatusOr<Json> result = editor.Run(command, parameters, "test");
    EXPECT_FALSE(result.ok()) << command << parameters;
    return std::string(result.status().message());
  }
  // To an entity of the scene, and saves that.
  void AddScript(const std::string& body) {
    Run(editor_, "script.write",
        {{"path", "scripts/main.lua"},
         {"text", "local M = {}\n" + body + "\nreturn M"}});
    const Json asset =
        Run(editor_, "asset.get", {{"asset", "scripts/main.lua"}});
    const Json entity = Run(editor_, "entity.create", {{"name", "main"}});
    Run(editor_, "component.add",
        {{"entity", entity["entity"]},
         {"component", "Script"},
         {"fields",
          {{"scripts", Json::array({{{"script", asset["asset"]}}})}}}});
    Run(editor_, "scene.save");
  }
  Editor::Options Options(const fs::path& templates) {
    return {.logger = &logger_,
            .log = &log_,
            .jobs = &jobs_,
            .create_renderer = {},
            .templates = templates};
  }

  fs::path project() const { return directory_.path() / "project"; }
  fs::path exported() const { return project() / "export"; }

  TempDir directory_;
  TempDir templates_;
  Logger logger_;
  LogHistory log_{100};
  JobSystem jobs_{2};
  // With the real player for this computer.
  Editor editor_{Options(MOENGINE_TEMPLATES_DIRECTORY)};
  Editor fake_{Options(templates_.path())};
};

TEST_F(ExportCommandsTest, ExportsAGameThatRuns) {
  Open(editor_);
  AddScript("function M:on_start() print('hello') end");
  const Json report = Run(editor_, "export.run");
  EXPECT_EQ(report["was_tested"], true);
  EXPECT_EQ(report["asset_count"], 1);
  EXPECT_EQ(report["scenes"], Json::array({"scenes/main.scene.json"}));
  EXPECT_TRUE(fs::exists(PathFromUtf8(report["program"].get<std::string>())));
  EXPECT_GT(report["archive_megabytes"], 1);
  const Json test = Run(editor_, "export.smoke_test", {{"frames", 5}});
  EXPECT_EQ(test["passed"], true) << test;
  EXPECT_TRUE(test["errors"].empty());
}

TEST_F(ExportCommandsTest, DoesNotReplaceAGameWithABrokenOne) {
  Open(editor_);
  Run(editor_, "scene.save");
  const fs::path program =
      PathFromUtf8(Run(editor_, "export.run")["program"].get<std::string>());
  AddScript("function M:on_update() error('broken') end");
  EXPECT_THAT(Fail(editor_, "export.run"), HasSubstr("broken"));
  EXPECT_TRUE(fs::exists(program));
  EXPECT_EQ(Run(editor_, "export.smoke_test")["passed"], true);
  // Nothing else is left.
  EXPECT_EQ(std::distance(fs::directory_iterator(exported()), {}), 1);

  // On purpose, it can be exported.
  EXPECT_EQ(Run(editor_, "export.run", {{"test", false}})["was_tested"], false);
  const Json test = Run(editor_, "export.smoke_test", {{"frames", 3}});
  EXPECT_EQ(test["passed"], false);
  ASSERT_EQ(test["errors"].size(), 1) << test;
  EXPECT_THAT(test["errors"][0].get<std::string>(), HasSubstr("broken"));
}

// Everything but running it works on any computer.
TEST_F(ExportCommandsTest, ExportsForAllPlatforms) {
  Open(fake_);
  Run(fake_, "project.set_settings", {{"settings", {{"version", "2.1"}}}});
  Run(fake_, "scene.save");
  const auto run = [&](const char* platform) {
    return Run(fake_, "export.run", {{"platform", platform}, {"test", false}});
  };
  run("windows-x64");
  run("linux-x64");
  const Json report = run("macos-arm64");
  EXPECT_EQ(report["platform"], "macos-arm64");

  const fs::path windows = exported() / "windows-x64";
  EXPECT_EQ(ReadRaw(windows / "My Game" / "My Game.exe"),
            "program for Windows");
  EXPECT_EQ(ReadRaw(windows / "My Game" / "THIRD_PARTY_NOTICES.md"), "notices");
  EXPECT_TRUE(fs::exists(windows / "My Game-2.1-windows-x64.zip"));
  const fs::path linux_game = exported() / "linux-x64";
  EXPECT_EQ(ReadRaw(linux_game / "My Game" / "My Game"), "program");
  EXPECT_TRUE(fs::exists(linux_game / "My Game-2.1-linux-x64.tar.gz"));
  const fs::path contents =
      exported() / "macos-arm64" / "My Game.app" / "Contents";
  EXPECT_EQ(ReadRaw(contents / "MacOS" / "My Game"), "program");
  EXPECT_EQ(ReadRaw(contents / "Frameworks" / "libMoltenVK.dylib"), "library");
  const std::string plist = ReadRaw(contents / "Info.plist");
  EXPECT_THAT(plist, HasSubstr("<string>My: Game</string>"));
  EXPECT_THAT(plist, HasSubstr("<string>game.moengine.mygame</string>"));
  EXPECT_THAT(plist, HasSubstr("<string>2.1</string>"));

  // The same package for each.
  const std::string package = ReadRaw(windows / "My Game" / "game.mopak");
  EXPECT_EQ(ReadRaw(linux_game / "My Game" / "game.mopak"), package);
  EXPECT_EQ(ReadRaw(contents / "Resources" / "game.mopak"), package);
  const auto opened = GamePackage::Open(windows / "My Game" / "game.mopak");
  ASSERT_EQ(opened.status(), OkStatus());
  EXPECT_EQ((*opened)->settings().version, "2.1");
  EXPECT_EQ(*(*opened)->ReadScene("scenes/main.scene.json"),
            ReadRaw(project() / "scenes" / "main.scene.json"));
}

TEST_F(ExportCommandsTest, UsesTheIdentifierAndEscapesNames) {
  Open(fake_);
  Run(fake_, "scene.save");
  const auto plist = [&](const Json& settings) {
    Run(fake_, "project.set_settings", {{"settings", settings}});
    const Json report = Run(fake_, "export.run",
                            {{"platform", "macos-arm64"}, {"test", false}});
    return ReadRaw(PathFromUtf8(report["program"].get<std::string>()) /
                   "Contents" / "Info.plist");
  };
  EXPECT_THAT(plist({{"name", "A & <B>"}}),
              HasSubstr("<string>A &amp; &lt;B&gt;</string>"));
  // Without any letter that an identifier can have.
  const std::string other = plist({{"name", "\xC3\xBC"}});
  EXPECT_THAT(other, HasSubstr("<string>game.moengine.x"));
  EXPECT_THAT(plist({{"export", {{"identifier", "com.example.a"}}}}),
              HasSubstr("<string>com.example.a</string>"));
}

TEST_F(ExportCommandsTest, RefusesMistakes) {
  Open(fake_);
  EXPECT_THAT(Fail(fake_, "export.run", {{"platform", "amiga"}}),
              HasSubstr("use windows-x64, linux-x64 or macos-arm64"));
  EXPECT_THAT(Fail(fake_, "export.run", {{"directory", "."}}),
              HasSubstr("must not be the project"));
  EXPECT_FALSE(Fail(fake_, "export.run", {{"directory", "../x"}}).empty());
  EXPECT_THAT(Fail(fake_, "export.smoke_test"),
              HasSubstr("there is no exported game"));

  Run(fake_, "entity.create", {{"name", "new"}});
  EXPECT_THAT(Fail(fake_, "export.run"), HasSubstr("not saved"));
  Run(fake_, "scene.save");
  Run(fake_, "project.set_settings",
      {{"settings", {{"start_scene", "gone.scene.json"}}}});
  EXPECT_THAT(Fail(fake_, "export.run"),
              HasSubstr("project.json: the start scene"));
  EXPECT_FALSE(fs::exists(exported()));
}

// What a person has put there.
TEST_F(ExportCommandsTest, NeverDeletesOtherFiles) {
  Open(fake_);
  Run(fake_, "scene.save");
  const fs::path other = exported() / "linux-x64" / "thesis.txt";
  fs::create_directories(other.parent_path());
  WriteRaw(other, "years of work");
  EXPECT_THAT(
      Fail(fake_, "export.run", {{"platform", "linux-x64"}, {"test", false}}),
      HasSubstr("is not an exported game"));
  EXPECT_EQ(ReadRaw(other), "years of work");
}

TEST_F(ExportCommandsTest, TellsWhatIsLeftOut) {
  Open(fake_);
  Run(fake_, "script.write",
      {{"path", "scripts/a.lua"}, {"text", "return {}"}});
  Run(fake_, "scene.save");
  const Json parameters = {{"platform", "linux-x64"}, {"test", false}};
  EXPECT_EQ(Run(fake_, "export.run", parameters)["left_out"],
            Json::array({"scripts/a.lua"}));
  Run(fake_, "project.set_settings",
      {{"settings", {{"export", {{"always_include", {"scripts", "gone"}}}}}}});
  const Json report = Run(fake_, "export.run", parameters);
  EXPECT_TRUE(report["left_out"].empty());
  EXPECT_THAT(report["warnings"].dump(), HasSubstr("gone"));
}

TEST_F(ExportCommandsTest, ChecksTemplates) {
  Open(fake_);
  Run(fake_, "scene.save");
  const auto available = [&] {
    std::vector<std::string> names;
    const Json list = Run(fake_, "export.platforms");
    for (const Json& entry : list["platforms"]) {
      if (entry["is_available"]) names.push_back(entry["platform"]);
    }
    return names;
  };
  EXPECT_EQ(available().size(), 3);
  const fs::path file = templates_.path() / "linux-x64" / "template.json";
  WriteRaw(file, R"({"format": "moengine.template", "version": "0.0.1"})");
  EXPECT_THAT(available(), Not(Contains("linux-x64")));
  EXPECT_THAT(Fail(fake_, "export.run", {{"platform", "linux-x64"}}),
              HasSubstr("is from version \"0.0.1\""));
  fs::remove(file);
  EXPECT_THAT(Fail(fake_, "export.run", {{"platform", "linux-x64"}}),
              HasSubstr("no export template for linux-x64"));
}

TEST_F(ExportCommandsTest, StaysInTheProjectIfItHasTo) {
  Editor::Options options = Options(templates_.path());
  Open(fake_);
  Run(fake_, "scene.save");
  options.allow_outside_files = false;
  Editor editor(options);
  ASSERT_EQ(editor.OpenProject(project()), OkStatus());
  const Json outside = {{"directory", Utf8FromPath(directory_.path() / "out")},
                        {"platform", "linux-x64"},
                        {"test", false}};
  EXPECT_THAT(Fail(editor, "export.run", outside),
              HasSubstr("only write to directories in the project"));
  Run(editor, "export.run", {{"platform", "linux-x64"}, {"test", false}});
  // Otherwise, it can be anywhere.
  Run(fake_, "export.run", outside);
  EXPECT_TRUE(fs::exists(directory_.path() / "out" / "linux-x64"));
}

}  // namespace
}  // namespace moengine
