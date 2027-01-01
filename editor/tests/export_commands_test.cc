#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "game_export.h"
#include "moengine/core/file_system.h"
#include "moengine/core/job_system.h"
#include "moengine/core/json.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/editor.h"
#include "moengine/editor/image.h"
#include "moengine/editor/log_history.h"
#include "moengine/runtime/game_package.h"
#include "signing.h"
#include "small_program.h"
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
      WriteRaw(path / "moengine-player.exe", SmallProgram());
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
  const std::string program = ReadRaw(windows / "My Game" / "My Game.exe");
  EXPECT_EQ(program.substr(0x200, 0x200), SmallProgram().substr(0x200, 0x200));
  EXPECT_THAT(program, HasSubstr("<activeCodePage"));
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

TEST_F(ExportCommandsTest, GivesGamesAnIcon) {
  Open(fake_);
  Run(fake_, "scene.save");
  Run(fake_, "project.set_settings",
      {{"settings", {{"export", {{"icon", "art/icon.png"}}}}}});
  const auto parameters = [](const char* platform) {
    return Json{{"platform", platform}, {"test", false}};
  };
  EXPECT_THAT(Fail(fake_, "export.run", parameters("linux-x64")),
              HasSubstr("the icon \"art/icon.png\" does not exist"));
  fs::create_directory(project() / "art");
  WriteRaw(project() / "art" / "icon.png", "no picture");
  EXPECT_THAT(Fail(fake_, "export.run", parameters("linux-x64")),
              HasSubstr("the icon art/icon.png: "));
  const std::vector<uint8_t> pixels(size_t{256} * 256 * 4, 255);
  const std::string png = *EncodePng(256, 256, pixels);
  WriteRaw(project() / "art" / "icon.png", png);
  for (const char* const platform :
       {"windows-x64", "linux-x64", "macos-arm64"}) {
    Run(fake_, "export.run", parameters(platform));
  }
  const auto package =
      GamePackage::Open(exported() / "linux-x64" / "My Game" / "game.mopak");
  ASSERT_EQ(package.status(), OkStatus());
  EXPECT_EQ((*package)->ReadIcon()->width, 256);
  EXPECT_EQ(ReadRaw(exported() / "linux-x64" / "My Game" / "My Game.png"), png);
  EXPECT_THAT(ReadRaw(exported() / "windows-x64" / "My Game" / "My Game.exe"),
              HasSubstr(png));
  const fs::path contents =
      exported() / "macos-arm64" / "My Game.app" / "Contents";
  EXPECT_THAT(ReadRaw(contents / "Resources" / "icon.icns"), HasSubstr(png));
  EXPECT_THAT(ReadRaw(contents / "Info.plist"),
              HasSubstr("<key>CFBundleIconFile</key>"));
}

TEST_F(ExportCommandsTest, SaysWhenItCannotSign) {
  Open(fake_);
  Run(fake_, "scene.save");
  const auto fail = [&](const char* platform, const char* certificate,
                        const char* profile) {
    return Fail(fake_, "export.run",
                {{"platform", platform},
                 {"certificate", certificate},
                 {"notary_profile", profile}});
  };
  EXPECT_THAT(fail("linux-x64", "x", ""), HasSubstr("are not signed"));
  EXPECT_THAT(fail("macos-arm64", "", "me"), HasSubstr("with a certificate"));
#ifdef __APPLE__
  EXPECT_THAT(fail("windows-x64", "x", ""), HasSubstr("on that system"));
  EXPECT_THAT(fail("macos-arm64", "no such certificate", ""),
              HasSubstr("codesign failed: "));
#else
  EXPECT_THAT(fail("macos-arm64", "x", ""), HasSubstr("on that system"));
#endif
#ifdef _WIN32
  EXPECT_THAT(fail("windows-x64", std::string(40, 'A').c_str(), ""),
              HasSubstr("there is no such certificate"));
  EXPECT_THAT(fail("windows-x64", "x", "me"), HasSubstr("can be notarized"));
#endif
  EXPECT_FALSE(fs::exists(exported() / "macos-arm64"));
}

#ifdef __APPLE__
// Without that, Macs do not start games that were downloaded.
TEST_F(ExportCommandsTest, MakesAppsWithAValidSignature) {
  Open(editor_);
  Run(editor_, "project.set_settings",
      {{"settings", {{"name", "\xC3\x9C: Game"}}}});
  Run(editor_, "scene.save");
  const Json report = Run(editor_, "export.run");
  const auto verify = [&](const std::string& path) {
    return RunSystemTool("/usr/bin/codesign",
                         {"--verify", "--deep", "--strict", path});
  };
  EXPECT_EQ(verify(report["program"]), OkStatus());
  // It is also in the archive.
  const fs::path unpacked = directory_.path() / "unpacked";
  ASSERT_EQ(RunSystemTool("/usr/bin/ditto", {"-x", "-k", report["archive"],
                                             Utf8FromPath(unpacked)}),
            OkStatus());
  EXPECT_EQ(verify(Utf8FromPath(unpacked / "\xC3\x9C Game.app")), OkStatus());
}

TEST_F(ExportCommandsTest, SignsAndNotarizes) {
  Open(fake_);
  Run(fake_, "scene.save");
  std::vector<std::string> calls;
  const auto platform = FindExportPlatform("macos-arm64");
  ASSERT_EQ(platform.status(), OkStatus());
  const auto game = ExportGame(
      {.project = fake_.project(),
       .jobs = &jobs_,
       .templates = templates_.path(),
       .platform = *platform,
       .directory = exported(),
       .test = false,
       .certificate = "Me",
       .notary_profile = "me",
       .run_tool = [&](const std::string& program,
                       const std::vector<std::string>& arguments) {
         calls.push_back(program + " " + arguments[0]);
         const fs::path contents = PathFromUtf8(arguments.back()) / "Contents";
         if (arguments[0] == "--force" && fs::exists(contents)) {
           fs::create_directory(contents / "_CodeSignature");
           WriteRaw(contents / "_CodeSignature" / "CodeResources", "signature");
         }
         if (arguments[0] == "stapler") {
           WriteRaw(contents / "CodeResources", "ticket");
         }
         return OkStatus();
       }});
  ASSERT_EQ(game.status(), OkStatus());
  EXPECT_THAT(calls, testing::ElementsAre("/usr/bin/codesign --force",
                                          "/usr/bin/codesign --force",
                                          "/usr/bin/xcrun notarytool",
                                          "/usr/bin/xcrun stapler"));
  const std::string archive = ReadRaw(game->archive);
  EXPECT_THAT(archive, HasSubstr("_CodeSignature/CodeResources"));
  EXPECT_THAT(archive, HasSubstr("My Game.app/Contents/CodeResources"));
}
#endif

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
  // Without any letter that an identifier or codesign can have.
  const std::string other = plist({{"name", "\xC3\xBC"}});
  EXPECT_THAT(other, HasSubstr("<string>game.moengine.x"));
  EXPECT_THAT(other, HasSubstr("<string>Game</string>"));
  EXPECT_THAT(other, HasSubstr("<string>\xC3\xBC</string>"));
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

TEST_F(ExportCommandsTest, KeepsTheLastExportIfTheNextCannotBeMoved) {
  Open(fake_);
  Run(fake_, "scene.save");
  Run(fake_, "export.run", {{"platform", "linux-x64"}, {"test", false}});
  const fs::path last = exported() / "linux-x64";
  EXPECT_FALSE(ReplaceExport(directory_.path() / "gone", last).ok());
  EXPECT_TRUE(fs::exists(last / "export.json"));
  // Nothing else is left.
  EXPECT_EQ(std::distance(fs::directory_iterator(exported()), {}), 1);
}

// As virus scanners do on Windows. Other systems do not mind.
TEST_F(ExportCommandsTest, WaitsForProgramsThatReadTheLastExport) {
  Open(fake_);
  Run(fake_, "scene.save");
  const Json parameters = {{"platform", "linux-x64"}, {"test", false}};
  Run(fake_, "export.run", parameters);
  const fs::path last = exported() / "linux-x64";
  WriteRaw(last / "old.txt", "old");
  std::ifstream reader(last / "export.json");
  ASSERT_TRUE(reader.is_open());
  const JobSystem::Handle scanner = jobs_.Submit([&reader] {
    std::this_thread::sleep_for(std::chrono::seconds(3));
    reader.close();
  });
  Run(fake_, "export.run", parameters);
  jobs_.Wait(scanner);
  EXPECT_TRUE(fs::exists(last / "export.json"));
  EXPECT_FALSE(fs::exists(last / "old.txt"));
  EXPECT_EQ(std::distance(fs::directory_iterator(exported()), {}), 1);
}

#ifdef _WIN32
TEST_F(ExportCommandsTest, KeepsTheLastExportWhileItIsInUse) {
  Open(fake_);
  Run(fake_, "scene.save");
  const Json parameters = {{"platform", "linux-x64"}, {"test", false}};
  Run(fake_, "export.run", parameters);
  const fs::path last = exported() / "linux-x64";
  const std::ifstream reader(last / "export.json");
  EXPECT_THAT(Fail(fake_, "export.run", parameters), HasSubstr("close it"));
  EXPECT_TRUE(fs::exists(last / "export.json"));
  EXPECT_TRUE(fs::exists(last / "My Game" / "game.mopak"));
}
#endif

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
