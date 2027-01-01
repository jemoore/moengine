#include "moengine/editor/play_commands.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "moengine/core/job_system.h"
#include "moengine/core/json.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/command_registry.h"
#include "moengine/editor/editor_session.h"
#include "moengine/editor/engine_commands.h"
#include "moengine/editor/log_history.h"
#include "moengine/editor/play_mode.h"
#include "moengine/editor/project.h"
#include "moengine/editor/scene_commands.h"
#include "moengine/runtime/game.h"
#include "moengine/scene/component_registry.h"
#include "temp_dir.h"
#include "test_gpu.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

constexpr std::string_view kProject = R"({
  "format": "moengine.project", "name": "Test",
  "input": { "actions": { "jump": ["Space"], "quit": ["Q"] },
             "axes": { "move": { "positive": ["D"], "negative": ["A"] } } }
})";

constexpr std::string_view kPlayer = R"(
local Player = { properties = { step = { type = "int", default = 1 } } }
function Player:on_start() self.jumps = 0 Log.info("ready") end
function Player:on_update()
  if Input.is_pressed("jump") then self.jumps = self.jumps + self.step end
  if Input.is_pressed("quit") then App.quit() end
  self.move = Input.axis("move")
end
return Player)";

// Does everything as an agent would: only with commands.
class PlayCommandsTest : public testing::Test {
 protected:
  PlayCommandsTest() {
    WriteRaw(directory_.path() / "project.json", kProject);
    logger_.AddSink(log_);
    RegisterEngineComponents(components_);
    project_ = *Project::Open(directory_.path(), components_, logger_);
    play_ = std::make_unique<PlayMode>(
        PlayMode::Options{.project = project_.get(),
                          .components = &components_,
                          .logger = &logger_,
                          .jobs = &jobs_,
                          .create_renderer = [this](Renderer::Options options) {
                            StatusOr<std::unique_ptr<Renderer>> renderer =
                                CreateTestRenderer(std::move(options));
                            renderer_status_ = renderer.status();
                            return renderer;
                          }});
    session_ = std::make_unique<EditorSession>(EditorSession::Options{
        .files = project_->files(),
        .components = &components_,
        .read_prefab =
            [this](const AssetRef& asset) {
              return project_->ReadPrefab(asset);
            },
        .refresh_assets = [this] { return play_->RefreshAssets(); }});
    RegisterSceneCommands(registry_);
    RegisterPlayCommands(registry_, play_, *log_);
    RegisterViewCommands(registry_, play_);
    RegisterScriptCommands(registry_, project_);
  }

  StatusOr<Json> Try(std::string_view command, const Json& parameters) {
    return registry_.Run(*session_, command, parameters, "test");
  }
  Json Run(std::string_view command,
           const Json& parameters = Json(Json::value_t::object)) {
    const StatusOr<Json> result = Try(command, parameters);
    EXPECT_EQ(result.status(), OkStatus()) << command << " " << parameters;
    return result.ok() ? *result : Json::object();
  }
  std::string Fail(std::string_view command,
                   const Json& parameters = Json(Json::value_t::object)) {
    const StatusOr<Json> result = Try(command, parameters);
    EXPECT_FALSE(result.ok()) << command << " " << parameters;
    return std::string(result.status().message());
  }
  Json Eval(std::string_view code) {
    return Run("play.eval", {{"code", code}})["result"]["value"];
  }

  // Returns the entity with the script.
  Json AddPlayer(std::string_view text = kPlayer) {
    const Json script =
        Run("script.write", {{"path", "scripts/player.lua"}, {"text", text}});
    return Run(
        "entity.create",
        {{"name", "player"},
         {"components",
          {{"Script",
            {{"scripts", {{{"script", script["script"]}}}}}}}}})["entity"];
  }

  static std::vector<std::string> Messages(const Json& entries) {
    std::vector<std::string> messages;
    for (const Json& entry : entries) messages.push_back(entry["message"]);
    return messages;
  }

  TempDir directory_;
  Logger logger_;
  const std::shared_ptr<LogHistory> log_ = std::make_shared<LogHistory>(1000);
  ComponentRegistry components_;
  JobSystem jobs_{2};
  std::unique_ptr<Project> project_;
  Status renderer_status_;
  std::unique_ptr<PlayMode> play_;
  std::unique_ptr<EditorSession> session_;
  CommandRegistry registry_;
};

// ---- Playing ---------------------------------------------------------------

TEST_F(PlayCommandsTest, PlaysTheEditedScene) {
  const Json player = AddPlayer();
  EXPECT_EQ(Run("play.state")["is_running"], false);
  const Json started = Run("play.start");
  EXPECT_EQ(started["is_running"], true);
  EXPECT_EQ(started["entity_count"], 1);
  EXPECT_EQ(started["frame"], 0);

  const Json step = Run("play.step", {{"frames", 30}});
  EXPECT_EQ(step["frames"], 30);
  EXPECT_EQ(step["state"]["frame"], 30);
  EXPECT_NEAR(step["state"]["time"].get<double>(), 0.5, 1e-6);
  EXPECT_THAT(Messages(step["log"]), ElementsAre("ready"));
  EXPECT_THAT(Run("play.step")["log"], IsEmpty());

  const Json entity = Run("play.entity", {{"entity", player}});
  EXPECT_EQ(entity["entity"]["name"], "player");
  ASSERT_THAT(entity["scripts"], SizeIs(1));
  EXPECT_EQ(entity["scripts"][0]["script"]["path"], "scripts/player.lua");
  EXPECT_EQ(entity["scripts"][0]["has_failed"], false);
  EXPECT_EQ(entity["scripts"][0]["fields"]["jumps"], 0);

  // What happens in the game does not change the edited scene.
  Eval("Scene.find('player'):destroy()");
  Run("play.step");
  EXPECT_THAT(Run("play.query")["entities"], IsEmpty());
  EXPECT_EQ(Run("scene.tree")["total"], 1);
  EXPECT_FALSE(Run("play.stop")["is_running"].get<bool>());
  EXPECT_EQ(Run("scene.tree")["total"], 1);

  // Again from the beginning.
  Run("play.start");
  EXPECT_EQ(Run("play.query", {{"name", "play"}})["total"], 1);
}

TEST_F(PlayCommandsTest, TheScriptInTheGuideWorks) {
  RegisterEngineCommands(registry_, components_);
  const std::string guide = Run("engine.describe")["guide"];
  constexpr std::string_view kBegin = "```lua\n";
  const size_t begin = guide.find(kBegin) + kBegin.size();
  std::string script = guide.substr(begin, guide.find("```", begin) - begin);
  ASSERT_THAT(script, HasSubstr("\"move_x\""));
  // The name of the axis in this project.
  script.replace(script.find("move_x"), 6, "move");
  const Json player = AddPlayer(script);
  Run("play.start");
  Run("input.set_axis", {{"axis", "move"}, {"value", 1}});
  EXPECT_THAT(Run("play.step", {{"frames", 60}})["log"], IsEmpty());
  const Json entity = Run("play.entity", {{"entity", player}})["entity"];
  EXPECT_NEAR(entity["world_position"][0].get<double>(), 2, 1e-3);
}

TEST_F(PlayCommandsTest, UsesFilesThatAnotherProgramChanged) {
  AddPlayer();
  WriteRaw(directory_.path() / "assets/scripts/player.lua",
           "return { on_start = function() Log.info('changed') end }");
  Run("play.start");
  EXPECT_THAT(Messages(Run("play.step")["log"]), ElementsAre("changed"));
}

TEST_F(PlayCommandsTest, NeedsARunningGame) {
  for (const auto& [command, parameters] :
       std::vector<std::pair<std::string, Json>>{
           {"play.step", Json::object()},
           {"play.query", Json::object()},
           {"play.entity", {{"entity", EntityId::Random().ToString()}}},
           {"play.eval", {{"code", "1"}}},
           {"input.press", {{"name", "jump"}}},
           {"input.release", {{"name", "jump"}}},
           {"input.set_axis", {{"axis", "move"}}},
           {"input.move_mouse", Json::object()},
           {"input.sequence", {{"steps", Json::array()}}},
           {"view.screenshot", {{"source", "game"}}}}) {
    EXPECT_THAT(Fail(command, parameters), HasSubstr("play.start"));
  }
}

TEST_F(PlayCommandsTest, PlaysOtherScenes) {
  Run("scene.create", {{"path", "scenes/a.scene.json"}});
  Run("entity.create", {{"name", "in the file"}});
  Run("scene.save");
  Run("scene.create", {{"path", "scenes/b.scene.json"}});
  Run("entity.create", {{"name", "not saved"}});
  EXPECT_EQ(Run("play.start")["scene"], "scenes/b.scene.json");
  EXPECT_EQ(Eval("Scene.find('not saved') ~= nil"), true);

  Run("play.start", {{"scene", "scenes/b.scene.json"}});
  EXPECT_EQ(Eval("Scene.find('not saved') ~= nil"), true);

  Eval("Scene.load('scenes/a')");
  Run("play.step");
  EXPECT_EQ(Run("play.state")["scene"], "scenes/a.scene.json");
  EXPECT_EQ(Eval("Scene.find('in the file') ~= nil"), true);
  // As it is in the editor, not in the file.
  Eval("Scene.load('scenes/b')");
  Run("play.step");
  EXPECT_EQ(Eval("Scene.find('not saved') ~= nil"), true);

  EXPECT_EQ(
      Run("play.start", {{"scene", "scenes/a.scene.json"}})["entity_count"], 1);
  // Then none runs.
  Fail("play.start", {{"scene", "scenes/none.scene.json"}});
  EXPECT_EQ(Run("play.state")["is_running"], false);
}

TEST_F(PlayCommandsTest, IsTheSameInEachRun) {
  AddPlayer();
  const auto play = [&](int seed) {
    Run("play.start", {{"seed", seed}});
    Run("input.sequence", {{"steps", {{{"tap", {"jump"}}, {"frames", 5}}}}});
    return Eval("{ Random.range(0, 1), Random.range(0, 1) }");
  };
  const Json first = play(1);
  EXPECT_EQ(play(1), first);
  EXPECT_NE(play(2), first);
}

TEST_F(PlayCommandsTest, GamesCanQuit) {
  AddPlayer();
  Run("play.start");
  Run("input.press", {{"name", "quit"}});
  const Json step = Run("play.step", {{"frames", 100}});
  EXPECT_EQ(step["frames"], 1);
  EXPECT_EQ(step["state"]["has_quit"], true);
  EXPECT_EQ(Run("play.step")["frames"], 0);
}

TEST_F(PlayCommandsTest, StopsWhenItTakesTooLong) {
  Run("play.start");
  const auto times = play_->Step(1000, std::chrono::milliseconds(-1));
  ASSERT_EQ(times.status(), OkStatus());
  EXPECT_EQ(times->frames, 0);
}

TEST_F(PlayCommandsTest, ShowsErrorsOfScripts) {
  const Json player = AddPlayer(
      "return { on_update = function(self) local a = nil; a.b = 1 end }");
  Run("play.start");
  const Json step = Run("play.step", {{"frames", 3}});
  ASSERT_THAT(step["log"], SizeIs(1));
  EXPECT_EQ(step["log"][0]["level"], "error");
  EXPECT_THAT(step["log"][0]["message"].get<std::string>(),
              HasSubstr("scripts/player.lua:1"));
  EXPECT_EQ(step["log"][0]["fields"]["entity"], "player");
  EXPECT_EQ(
      Run("play.entity", {{"entity", player}})["scripts"][0]["has_failed"],
      true);
  EXPECT_THAT(Fail("play.eval", {{"code", "nope.x"}}), HasSubstr("nope"));
}

TEST_F(PlayCommandsTest, SeesTheSizeOfTheScreen) {
  Run("play.start", {{"width", 640}, {"height", 360}});
  EXPECT_EQ(Eval("Ui.screen_size()"), Json({640, 360}));
}

// ---- Input
// -------------------------------------------------------------------

TEST_F(PlayCommandsTest, PressesActionsAndButtons) {
  AddPlayer();
  Run("play.start");
  const auto jumps = [&] {
    return Eval("Scene.find('player'):script('player').jumps");
  };
  Run("play.step");
  Run("input.press", {{"name", "jump"}});
  Run("play.step", {{"frames", 3}});
  EXPECT_EQ(jumps(), 1);
  EXPECT_EQ(Eval("Input.is_down('jump')"), true);
  Run("input.release", {{"name", "jump"}});
  Run("play.step");
  EXPECT_EQ(Eval("Input.is_down('jump')"), false);
  // The key of the action.
  Run("input.press", {{"name", "Space"}});
  Run("play.step");
  EXPECT_EQ(jumps(), 2);

  EXPECT_THAT(Fail("input.press", {{"name", "jmp"}}),
              HasSubstr("did you mean \"jump\"?"));
  EXPECT_THAT(Fail("input.press", {{"name", "Spce"}}),
              HasSubstr("did you mean \"Space\"?"));
}

TEST_F(PlayCommandsTest, MovesAxesAndTheMouse) {
  AddPlayer();
  Run("play.start");
  Run("input.set_axis", {{"axis", "move"}, {"value", -0.5}});
  Run("play.step", {{"frames", 2}});
  EXPECT_EQ(Eval("Input.axis('move')"), -0.5);
  EXPECT_THAT(Fail("input.set_axis", {{"axis", "mvoe"}}),
              HasSubstr("did you mean \"move\"?"));

  Run("input.move_mouse", {{"position", {30, 40}}, {"scroll", {0, 1}}});
  Run("play.step");
  EXPECT_EQ(Eval("Input.mouse_position()"), Json({30, 40}));
  EXPECT_EQ(Eval("Input.mouse_delta()"), Json({30, 40}));
  EXPECT_EQ(Eval("Input.scroll()"), Json({0, 1}));
  Run("input.move_mouse", {{"delta", {5, 0}}});
  Run("play.step");
  EXPECT_EQ(Eval("Input.mouse_position()"), Json({30, 40}));
  EXPECT_EQ(Eval("Input.mouse_delta()"), Json({5, 0}));
}

TEST_F(PlayCommandsTest, PlaysSequences) {
  AddPlayer();
  Run("play.start");
  const Json result =
      Run("input.sequence", {{"steps",
                              {{{"tap", {"jump"}}},
                               {{"frames", 2}},
                               {{"tap", {"jump"}}, {"frames", 3}},
                               {{"press", {"D"}}, {"frames", 1}},
                               {{"axes", {{"move", -0.25}}}}}}});
  EXPECT_EQ(result["frames"], 8);
  EXPECT_EQ(result["state"]["frame"], 8);
  EXPECT_THAT(Messages(result["log"]), ElementsAre("ready"));
  EXPECT_EQ(Eval("Scene.find('player'):script('player').jumps"), 2);
  EXPECT_EQ(Eval("Scene.find('player'):script('player').move"), 0.75);
  Run("input.sequence", {{"steps", {{{"release", {"D"}}}}}});
  EXPECT_EQ(Eval("Scene.find('player'):script('player').move"), -0.25);

  // Nothing happens if anything is wrong.
  EXPECT_THAT(Fail("input.sequence",
                   {{"steps", {{{"tap", {"jump"}}}, {{"tap", {"jupm"}}}}}}),
              HasSubstr("steps[1]: there is no action or button \"jupm\""));
  EXPECT_THAT(Fail("input.sequence", {{"steps", {{{"axes", {{"move", 2}}}}}}}),
              HasSubstr("from -1 to 1"));
  EXPECT_THAT(Fail("input.sequence",
                   {{"steps", {{{"frames", 3600}}, {{"frames", 1}}}}}),
              HasSubstr("3600 frames"));
  EXPECT_EQ(Run("play.state")["frame"], 9);

  // Stops when the game quits.
  EXPECT_EQ(
      Run("input.sequence",
          {{"steps",
            {{{"tap", {"quit"}}, {"frames", 5}}, {{"frames", 5}}}}})["frames"],
      1);
}

// ---- Scripts
// -----------------------------------------------------------------

TEST_F(PlayCommandsTest, WritesScripts) {
  Json written = Run("script.write",
                     {{"path", "assets/scripts/a.lua"}, {"text", "return {}"}});
  EXPECT_EQ(written["is_new"], true);
  EXPECT_EQ(written["script"]["path"], "scripts/a.lua");
  const Json id = written["script"]["id"];
  EXPECT_EQ(Run("script.read", {{"path", "scripts/a.lua"}})["text"],
            "return {}");
  written = Run("script.write",
                {{"path", "scripts/a.lua"}, {"text", "return { a = 1 }"}});
  EXPECT_EQ(written["is_new"], false);
  EXPECT_EQ(written["script"]["id"], id);

  EXPECT_THAT(
      Fail("script.write", {{"path", "scripts/a.lua"}, {"text", "return {"}}),
      HasSubstr("scripts/a.lua:1"));
  EXPECT_EQ(Run("script.read", {{"path", "scripts/a.lua"}})["text"],
            "return { a = 1 }");
  Fail("script.write", {{"path", "scripts/a.txt"}, {"text", ""}});
  Fail("script.write", {{"path", "../a.lua"}, {"text", "return {}"}});
  Fail("script.read", {{"path", "scripts/none.lua"}});
}

TEST_F(PlayCommandsTest, ChecksScripts) {
  Json check = Run("script.check", {{"path", "a.lua"}, {"text", "return 1"}});
  EXPECT_EQ(check["is_valid"], true);
  EXPECT_EQ(check["problem"], "");
  check = Run("script.check", {{"path", "a.lua"}, {"text", "\nreturn +"}});
  EXPECT_EQ(check["is_valid"], false);
  EXPECT_THAT(check["problem"].get<std::string>(), HasSubstr("a.lua:2"));
}

TEST_F(PlayCommandsTest, RunningGamesUseNewScripts) {
  AddPlayer();
  Run("play.start");
  Run("play.step");
  EXPECT_EQ(Eval("Scene.find('player'):script('player').jumps"), 0);
  AddPlayer(R"(return { on_update = function(self) self.jumps = 100 end })");
  Run("play.step");
  EXPECT_EQ(Eval("Scene.find('player'):script('player').jumps"), 100);
}

// ---- Logs
// --------------------------------------------------------------------

TEST_F(PlayCommandsTest, ReadsLogs) {
  logger_.Info("a", "one", {{"key", "value"}});
  logger_.Warning("b", "two \xFF");
  logger_.Error("a", "three");
  Json log = Run("log.read");
  EXPECT_THAT(Messages(log["entries"]), ElementsAre("one", "two ?", "three"));
  EXPECT_EQ(log["entries"][0]["fields"]["key"], "value");
  EXPECT_EQ(log["entries"][1]["level"], "warning");
  EXPECT_EQ(log["has_more"], false);
  EXPECT_THAT(Messages(Run("log.read", {{"category", "a"}})["entries"]),
              ElementsAre("one", "three"));
  EXPECT_THAT(Messages(Run("log.read", {{"min_level", "error"}})["entries"]),
              ElementsAre("three"));
  log = Run("log.read", {{"limit", 2}});
  EXPECT_EQ(log["has_more"], true);
  log = Run("log.read", {{"after", log["entries"][1]["number"]}});
  EXPECT_THAT(Messages(log["entries"]), ElementsAre("three"));
}

TEST(LogHistoryTest, ForgetsTheOldest) {
  LogHistory log(2);
  for (const char* const message : {"a", "b", "c"}) {
    log.Write({.time = {},
               .level = LogLevel::kInfo,
               .category = "",
               .message = message,
               .fields = {}});
  }
  EXPECT_EQ(log.last_number(), 3u);
  const LogHistory::Page page = log.Read({}, 10);
  ASSERT_EQ(page.entries.size(), 2u);
  EXPECT_EQ(page.entries[0].number, 2u);
  EXPECT_EQ(page.entries[1].entry.message, "c");
}

TEST_F(PlayCommandsTest, MeasuresTheGame) {
  EXPECT_EQ(Run("profile.read")["frames"], 0);
  AddPlayer();
  Run("play.start");
  Run("play.step", {{"frames", 10}});
  const Json profile = Run("profile.read");
  EXPECT_EQ(profile["frames"], 10);
  EXPECT_GT(profile["average_frame_ms"], 0);
  EXPECT_GE(profile["longest_frame_ms"], profile["average_frame_ms"]);
  EXPECT_EQ(profile["entity_count"], 1);
  EXPECT_GT(profile["script_memory_mb"], 0);
  std::vector<std::string> names;
  float sum = 0;
  for (const Json& system : profile["systems"]) {
    names.push_back(system["name"].get<std::string>());
    sum += system["milliseconds"].get<float>();
  }
  EXPECT_THAT(names, testing::IsSupersetOf({"input", "script", "physics"}));
  EXPECT_GT(sum, 0);
  EXPECT_LE(sum, profile["average_frame_ms"].get<float>() * 1.001f);
}

// ---- Pictures
// ----------------------------------------------------------------

TEST_F(PlayCommandsTest, ScreenshotsNeedACamera) {
  EXPECT_THAT(Fail("view.screenshot"), HasSubstr("no camera"));
  EXPECT_THAT(
      Fail("view.screenshot",
           {{"camera", {{"position", {1, 2, 3}}, {"target", {1, 2, 3}}}}}),
      HasSubstr("must not be at its target"));
}

TEST_F(PlayCommandsTest, PicturesShowWhatCodeHasChanged) {
  Run("entity.create",
      {{"name", "text"}, {"components", {{"UiText", {{"text", ""}}}}}});
  Run("play.start");
  Run("play.step");
  EXPECT_THAT(play_->GamePicture().overlay.quads, IsEmpty());
  Eval("Scene.find('text').UiText.text = 'abc'");
  EXPECT_THAT(play_->GamePicture().overlay.quads, SizeIs(3));
}

TEST_F(PlayCommandsTest, TakesScreenshots) {
  std::filesystem::create_directories(directory_.path() / "assets");
  std::filesystem::copy(
      std::filesystem::path(MOENGINE_SHOWCASE_DIRECTORY) / "assets/models",
      directory_.path() / "assets/models",
      std::filesystem::copy_options::recursive);
  WriteRaw(directory_.path() / "assets/paint.material.json",
           R"({ "base_color": [1, 0, 0, 1] })");
  ASSERT_EQ(play_->RefreshAssets(), OkStatus());
  Json mesh;
  Json material;
  for (const AssetInfo* const asset : project_->assets().List()) {
    const Json reference = {{"id", asset->id.ToString()},
                            {"path", asset->path}};
    if (asset->type == AssetType::kMesh) mesh = reference;
    if (asset->path == "paint.material.json") material = reference;
  }
  ASSERT_FALSE(material.is_null());
  ASSERT_FALSE(mesh.is_null());
  Run("entity.create", {{"name", "camera"},
                        {"components",
                         {{"Transform", {{"position", {0, 0, 5}}}},
                          {"Camera", Json::object()}}}});
  const Json shape =
      Run("entity.create",
          {{"name", "shape"},
           {"components",
            {{"MeshRenderer",
              {{"mesh", mesh}, {"materials", {material}}}}}}})["entity"];

  const StatusOr<Json> first =
      Try("view.screenshot",
          {{"width", 64}, {"height", 32}, {"list_entities", true}});
  MO_SKIP_WITHOUT_GPU(renderer_status_);
  ASSERT_EQ(first.status(), OkStatus());
  EXPECT_EQ((*first)["width"], 64);
  // "\x89PNG" in Base64.
  EXPECT_THAT((*first)["png"].get<std::string>(),
              testing::StartsWith("iVBORw0KGgo"));
  ASSERT_THAT((*first)["entities"], SizeIs(1));
  EXPECT_EQ((*first)["entities"][0]["entity"], shape);
  EXPECT_EQ((*first)["entities"][0]["position"], Json({32, 16}));
  EXPECT_EQ((*first)["entities"][0]["distance"], 5);

  // From above, which needs another direction that is up.
  const Json above =
      Run("view.screenshot",
          {{"camera", {{"position", {0, 10, 0}}, {"target", {0, 0, 0}}}},
           {"width", 64},
           {"height", 32},
           {"list_entities", true}});
  EXPECT_THAT(above["entities"], SizeIs(1));
  EXPECT_NE(above["png"], (*first)["png"]);
  // From behind the camera.
  EXPECT_THAT(Run("view.screenshot",
                  {{"camera", {{"position", {0, 0, 5}}, {"target", {0, 0, 9}}}},
                   {"width", 64},
                   {"height", 32},
                   {"list_entities", true}})["entities"],
              IsEmpty());

  // The game, and the edited scene at the same time.
  Run("play.start", {{"width", 64}, {"height", 32}});
  EXPECT_EQ(Run("view.screenshot")["png"], (*first)["png"]);
  Eval("Scene.find('shape'):destroy()");
  Run("play.step");
  const Json empty = Run("view.screenshot", {{"list_entities", true}});
  EXPECT_THAT(empty["entities"], IsEmpty());
  EXPECT_NE(empty["png"], (*first)["png"]);
  EXPECT_EQ(Run("view.screenshot",
                {{"source", "edited"}, {"width", 64}, {"height", 32}})["png"],
            (*first)["png"]);
  // A changed file shows in the next picture.
  std::filesystem::remove(directory_.path() / "assets/models/shapes.gltf");
  std::filesystem::remove(directory_.path() / "assets/models/shapes.gltf.meta");
  EXPECT_NE(Run("view.screenshot",
                {{"source", "edited"}, {"width", 64}, {"height", 32}})["png"],
            (*first)["png"]);
  const Json profile = Run("profile.read");
  EXPECT_THAT(profile["gpu_passes"], testing::Not(IsEmpty()));
  EXPECT_EQ(profile["graphics_problems"], 0);
}

}  // namespace
}  // namespace moengine
