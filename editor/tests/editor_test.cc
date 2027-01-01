#include "moengine/editor/editor.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/job_system.h"
#include "moengine/core/json.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/log_history.h"
#include "moengine/editor/recovery.h"
#include "temp_dir.h"
#include "test_gpu.h"

namespace moengine {
namespace {

using testing::Contains;
using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;

Json Nothing() { return Json::object(); }

std::string Text(const std::filesystem::path& path) {
  const std::u8string text = path.generic_u8string();
  return {text.begin(), text.end()};
}

class EditorTest : public testing::Test {
 protected:
  Json Run(std::string_view command, const Json& parameters = Nothing()) {
    const StatusOr<Json> result = editor_.Run(command, parameters, "test");
    EXPECT_EQ(result.status(), OkStatus()) << command << " " << parameters;
    return result.ok() ? *result : Json::object();
  }
  std::string Fail(std::string_view command,
                   const Json& parameters = Nothing()) {
    const StatusOr<Json> result = editor_.Run(command, parameters, "test");
    EXPECT_FALSE(result.ok()) << command << " " << parameters;
    return std::string(result.status().message());
  }
  Json Create(std::string_view name) {
    return Run("project.create",
               {{"directory", Text(directory_.path() / name)}, {"name", name}});
  }
  // The messages of project.validate.
  std::vector<std::string> Issues() {
    std::vector<std::string> messages;
    const Json result = Run("project.validate");
    for (const Json& issue : result["issues"]) {
      messages.push_back(
          std::string(issue["is_error"] ? "error " : "warning ") +
          issue["file"].get<std::string>() + ": " +
          issue["message"].get<std::string>());
    }
    return messages;
  }

  TempDir directory_;
  Logger logger_;
  LogHistory log_{100};
  JobSystem jobs_{1};
  Editor editor_{{.logger = &logger_,
                  .log = &log_,
                  .jobs = &jobs_,
                  .create_renderer = {}}};
};

TEST_F(EditorTest, WorksWithoutAProject) {
  EXPECT_THAT(Run("engine.describe")["guide"].get<std::string>(),
              HasSubstr("project.create"));
  Run("log.read");
  EXPECT_THAT(Fail("no.command"), HasSubstr("unknown command"));
  for (const auto& [name, command] : editor_.commands().commands()) {
    if (command.run_global) continue;
    EXPECT_THAT(Fail(name), HasSubstr("no project is open")) << name;
  }
}

TEST_F(EditorTest, CreatesProjects) {
  const Json created = Create("my game");
  EXPECT_EQ(created["name"], "my game");
  EXPECT_EQ(created["scene"], "scenes/main.scene.json");
  EXPECT_THAT(created["scenes"], ElementsAre("scenes/main.scene.json"));
  EXPECT_THAT(created["warnings"], IsEmpty());
  EXPECT_THAT(Issues(), IsEmpty());
  EXPECT_EQ(Run("project.validate")["is_valid"], true);
  EXPECT_EQ(Run("play.start")["entity_count"], 3);
  EXPECT_EQ(Run("play.step", {{"frames", 10}})["frames"], 10);

  // Only in an empty place.
  EXPECT_THAT(
      Fail("project.create",
           {{"directory", Text(directory_.path() / "my game")}, {"name", "x"}}),
      HasSubstr("not empty"));
  EXPECT_THAT(Fail("project.create", {{"directory", "x"}, {"name", "x"}}),
              HasSubstr("absolute"));
  EXPECT_THAT(
      Fail("project.create",
           {{"directory", Text(directory_.path() / "y")}, {"name", ""}}),
      HasSubstr("name"));
  EXPECT_FALSE(std::filesystem::exists(directory_.path() / "y"));
  EXPECT_EQ(Run("project.get_settings")["settings"]["name"], "my game");
}

TEST_F(EditorTest, SwitchesProjects) {
  Create("a");
  Run("script.write", {{"path", "a.lua"}, {"text", "return {}"}});
  Run("play.start");
  Create("b");
  EXPECT_EQ(Run("play.state")["is_running"], false);
  EXPECT_EQ(Run("asset.list")["total"], 0);
  Run("entity.create", {{"name", "not saved"}});

  const Json open_a = {{"directory", Text(directory_.path() / "a")}};
  EXPECT_THAT(Fail("project.open", open_a), HasSubstr("not saved"));
  EXPECT_THAT(
      Fail("project.create",
           {{"directory", Text(directory_.path() / "c")}, {"name", "c"}}),
      HasSubstr("not saved"));
  EXPECT_FALSE(std::filesystem::exists(directory_.path() / "c"));
  Run("scene.save");
  EXPECT_EQ(Run("project.open", open_a)["name"], "a");
  EXPECT_EQ(Run("asset.list")["total"], 1);
  // The commands of the session before are gone.
  Fail("edit.undo");

  // A mistake keeps the current one.
  Fail("project.open", {{"directory", Text(directory_.path())}});
  EXPECT_EQ(Run("project.get_settings")["settings"]["name"], "a");
  Run("entity.create");
  Json discard = open_a;
  discard["discard_changes"] = true;
  EXPECT_EQ(Run("project.open", discard)["scene"], "scenes/main.scene.json");
  EXPECT_EQ(Run("scene.state")["entity_count"], 3);
}

TEST_F(EditorTest, PlaysInRealTimeOnlyForPeople) {
  Create("game");
  EXPECT_THAT(Fail("play.set_real_time"), HasSubstr("play.start first"));
  EXPECT_THAT(Fail("play.start", {{"real_time", true}}),
              HasSubstr("play.step"));
  // It is not half started.
  EXPECT_EQ(Run("play.state")["is_running"], false);

  Editor editor({.logger = &logger_,
                 .log = &log_,
                 .jobs = &jobs_,
                 .create_renderer = {},
                 .interactive = true});
  ASSERT_EQ(editor.OpenProject(directory_.path() / "game"), OkStatus());
  const auto run = [&](std::string_view command, const Json& parameters) {
    const StatusOr<Json> result = editor.Run(command, parameters, "test");
    EXPECT_EQ(result.status(), OkStatus()) << command;
    return result.ok() ? *result : Json::object();
  };
  editor.Update(std::chrono::seconds(1));  // Nothing to do.
  run("scene.open", {{"path", "scenes/main.scene.json"}});
  run("play.start", Nothing());
  editor.Update(std::chrono::seconds(1));
  EXPECT_EQ(run("play.state", Nothing())["frame"], 0);
  run("play.set_real_time", {{"real_time", true}});
  for (int i = 0; i < 5; ++i) editor.Update(std::chrono::milliseconds(20));
  EXPECT_EQ(run("play.state", Nothing())["frame"], 5);
  EXPECT_NEAR(run("play.state", Nothing())["time"].get<float>(), 0.1f, 0.02f);
  // Half a second is measured together.
  EXPECT_EQ(run("profile.read", Nothing())["frames"], 0);
  for (int i = 0; i < 25; ++i) editor.Update(std::chrono::milliseconds(20));
  const Json profile = run("profile.read", Nothing());
  EXPECT_EQ(profile["frames"], 25);
  EXPECT_FALSE(profile["systems"].empty());
}

TEST_F(EditorTest, SharesARenderer) {
  int created = 0;
  Editor editor({.logger = &logger_,
                 .log = &log_,
                 .jobs = &jobs_,
                 .create_renderer = [&](const Renderer::Options&)
                     -> StatusOr<std::unique_ptr<Renderer>> {
                   ++created;
                   return Status(StatusCode::kUnavailable, "not this one");
                 }});
  EXPECT_EQ(editor.LoadAsset(AssetId::Random()).status().code(),
            StatusCode::kFailedPrecondition);
  StatusOr<std::unique_ptr<Renderer>> renderer = CreateTestRenderer(
      {.logger = &logger_,
       .load_asset = [&](const AssetId& id) { return editor.LoadAsset(id); }});
  MO_SKIP_WITHOUT_GPU(renderer.status());
  editor.UseRenderer(**renderer);
  Create("game");
  ASSERT_EQ(editor.OpenProject(directory_.path() / "game"), OkStatus());
  const StatusOr<Json> picture = editor.Run(
      "view.screenshot",
      {{"camera", Json::object()}, {"width", 32}, {"height", 32}}, "test");
  EXPECT_EQ(picture.status(), OkStatus());
  EXPECT_EQ(created, 0);
}

TEST_F(EditorTest, OpensProjectsWithMistakes) {
  Create("a");
  const std::filesystem::path root = directory_.path() / "a";
  WriteRaw(root / "scenes" / "main.scene.json", "{");
  const Json opened = Run("project.open", {{"directory", Text(root)}});
  EXPECT_EQ(opened["scene"], "");
  EXPECT_THAT(opened["warnings"][0].get<std::string>(),
              HasSubstr("the start scene could not be opened"));
  EXPECT_THAT(Issues(), Contains(HasSubstr("error scenes/main.scene.json: ")));
  EXPECT_EQ(Run("project.validate")["is_valid"], false);
}

TEST_F(EditorTest, FindsMissingIcons) {
  Create("a");
  const std::filesystem::path root = directory_.path() / "a";
  const auto set_icon = [&](const char* icon) {
    Run("project.set_settings", {{"settings", {{"export", {{"icon", icon}}}}}});
  };
  set_icon("icon.png");
  EXPECT_THAT(
      Issues(),
      ElementsAre("error project.json: the icon \"icon.png\" does not exist"));
  std::filesystem::create_directories(root / "assets");
  std::filesystem::copy_file(
      std::filesystem::path(MOENGINE_SHOWCASE_DIRECTORY) /
          "assets/textures/logo.png",
      root / "assets/icon.png");
  EXPECT_THAT(Issues(),
              ElementsAre(HasSubstr("did you mean \"assets/icon.png\"?")));
  set_icon("assets/icon.png");
  EXPECT_THAT(Issues(), IsEmpty());
}

TEST_F(EditorTest, KeepsCopiesOfWhatIsNotSaved) {
  Create("a");
  const Json open = {{"directory", Text(directory_.path() / "a")}};
  const auto copies = [&] {
    return ListRecoveryCopies(editor_.project()->files())->size();
  };
  Run("project.open", open);
  Run("entity.create", {{"name", "a"}});
  EXPECT_EQ(copies(), 0u);  // It is not time yet.

  Editor eager({.logger = &logger_,
                .log = &log_,
                .jobs = &jobs_,
                .create_renderer = {},
                .recovery_interval = std::chrono::milliseconds(0)});
  ASSERT_EQ(eager.Run("project.open", open, "test").status(), OkStatus());
  EXPECT_EQ(copies(), 0u);
  ASSERT_EQ(eager.Run("entity.create", {{"name", "a"}}, "test").status(),
            OkStatus());
  EXPECT_EQ(copies(), 1u);

  // Another project replaces this one only if the user agrees.
  Json discard = open;
  discard["discard_changes"] = true;
  ASSERT_EQ(eager.Run("project.open", discard, "test").status(), OkStatus());
  EXPECT_EQ(copies(), 0u);

  // In a window, time passes without commands.
  eager.session()->editor().Create("b", kNullEntity).value();
  eager.session()->Commit("test", "test");
  eager.Update(std::chrono::milliseconds(10));
  EXPECT_EQ(copies(), 1u);
}

TEST_F(EditorTest, TellsWhichProjectIsOpen) {
  std::vector<std::string> names;
  Editor editor({.logger = &logger_,
                 .log = &log_,
                 .jobs = &jobs_,
                 .create_renderer = {},
                 .on_open = [&](const Project& project) {
                   names.push_back(project.settings().name);
                 }});
  Create("a");
  Create("b");
  EXPECT_FALSE(editor.OpenProject(directory_.path() / "none").ok());
  for (const char* const name : {"a", "b"}) {
    ASSERT_EQ(editor.OpenProject(directory_.path() / name), OkStatus());
  }
  EXPECT_THAT(names, ElementsAre("a", "b"));
}

TEST_F(EditorTest, ReportsOnceThatItCannotKeepCopies) {
  Editor eager({.logger = &logger_,
                .log = &log_,
                .jobs = &jobs_,
                .create_renderer = {},
                .recovery_interval = std::chrono::milliseconds(0)});
  const auto log = std::make_shared<LogHistory>(100);
  logger_.AddSink(log);
  Create("a");
  // A file is where the directory should be.
  std::filesystem::create_directories(directory_.path() / "a/.moengine");
  WriteRaw(directory_.path() / "a/.moengine/recovery", "");
  ASSERT_EQ(eager.OpenProject(directory_.path() / "a"), OkStatus());
  for (int i = 0; i < 3; ++i) {
    EXPECT_EQ(eager.Run("entity.create", Json::object(), "test").status(),
              OkStatus());
  }
  const LogHistory::Page page = log->Read({}, 100);
  EXPECT_EQ(std::ranges::count_if(page.entries,
                                  [](const LogHistory::Numbered& numbered) {
                                    return numbered.entry.message.starts_with(
                                        "cannot keep a copy");
                                  }),
            1);
}

TEST_F(EditorTest, CanBeLimitedToOneProject) {
  Create("a");
  Editor limited({.logger = &logger_,
                  .log = &log_,
                  .jobs = &jobs_,
                  .create_renderer = {},
                  .allow_outside_files = false});
  const Json open = {{"directory", Text(directory_.path() / "a")}};
  EXPECT_EQ(limited.Run("project.open", open, "test").status().code(),
            StatusCode::kPermissionDenied);
  const Json create = {{"directory", Text(directory_.path() / "b")},
                       {"name", "b"}};
  EXPECT_EQ(limited.Run("project.create", create, "test").status().code(),
            StatusCode::kPermissionDenied);
  ASSERT_EQ(limited.OpenProject(directory_.path() / "a"), OkStatus());
  EXPECT_EQ(
      limited
          .Run("asset.import", {{"from", "/a.lua"}, {"path", "a.lua"}}, "test")
          .status()
          .code(),
      StatusCode::kPermissionDenied);
}

TEST_F(EditorTest, ChangesSettings) {
  Create("a");
  const Json changed =
      Run("project.set_settings",
          {{"settings",
            {{"version", "2.0"},
             {"input",
              {{"actions", {{"jump", {"Space"}}, {"fire", {"MouseLeft"}}}}}},
             {"physics", {{"layers", {"player"}}}}}}})["settings"];
  EXPECT_EQ(changed["version"], "2.0");
  EXPECT_EQ(changed["name"], "a");
  Run("project.set_settings",
      {{"settings", {{"input", {{"actions", {{"fire", nullptr}}}}}}}});
  Run("play.start");
  Run("input.press", {{"name", "jump"}});
  Fail("input.press", {{"name", "fire"}});

  EXPECT_THAT(Fail("project.set_settings", {{"settings", {{"nme", "b"}}}}),
              HasSubstr("did you mean \"name\"?"));
  Fail("project.set_settings",
       {{"settings", {{"input", {{"actions", {{"x", {"Spce"}}}}}}}}});
  // Saved, and without the mistakes.
  Run("project.open", {{"directory", Text(directory_.path() / "a")}});
  const Json settings = Run("project.get_settings")["settings"];
  EXPECT_EQ(settings["input"]["actions"], Json({{"jump", {"Space"}}}));
  EXPECT_EQ(settings["version"], "2.0");
}

TEST_F(EditorTest, FindsMistakesInProjects) {
  Create("a");
  const Json material = Run(
      "material.create", {{"path", "m.material.json"}})["assets"][0]["asset"];
  const Json script =
      Run("script.write", {{"path", "s.lua"}, {"text", "return {}"}})["script"];
  Json gone = material;
  gone["id"] = AssetId::Random().ToString();
  gone["path"] = "gone.png";
  Run("entity.create",
      {{"name", "wrong"},
       {"components",
        {{"MeshRenderer", {{"mesh", material}, {"materials", {gone}}}},
         {"Script",
          {{"scripts",
            {{{"script", script},
              {"properties", {{"sound", {{"asset", gone}}}}}}}}}}}}});
  Run("scene.save");
  Run("material.set",
      {{"asset", "m.material.json"},
       {"fields", {{"base_color_texture", {{"texture", script}}}}}});
  Run("scene.create", {{"path", "scenes/empty.scene.json"}});
  Run("project.set_settings",
      {{"settings", {{"start_scene", "scenes/none.scene.json"}}}});
  EXPECT_THAT(
      Issues(),
      testing::UnorderedElementsAre(
          "warning scenes/empty.scene.json: has no camera, so it shows nothing "
          "by itself",
          "error scenes/main.scene.json: \"wrong\": MeshRenderer needs an "
          "asset "
          "of the type mesh, but \"m.material.json\" has the type material",
          "error scenes/main.scene.json: \"wrong\": MeshRenderer uses an asset "
          "that does not exist: gone.png",
          "error scenes/main.scene.json: \"wrong\": Script uses an asset that "
          "does not exist: gone.png",
          "error project.json: the start scene \"scenes/none.scene.json\" does "
          "not exist",
          "error assets/m.material.json: the material needs an asset of the "
          "type texture, but \"s.lua\" has the type script"));
}

TEST_F(EditorTest, FindsMistakesInPrefabs) {
  Create("a");
  const Json gone = {{"id", AssetId::Random().ToString()},
                     {"path", "gone.png"}};
  const Json created =
      Run("entity.create",
          {{"name", "enemy"},
           {"components", {{"MeshRenderer", {{"materials", {gone}}}}}}});
  Run("prefab.create",
      {{"entity", created["entity"]}, {"path", "enemy.prefab.json"}});
  // The scene was not saved, so only the prefab has the mistake.
  EXPECT_THAT(Issues(), ElementsAre("error assets/enemy.prefab.json: "
                                    "\"enemy\": MeshRenderer uses an asset "
                                    "that does not exist: gone.png"));
}

}  // namespace
}  // namespace moengine
