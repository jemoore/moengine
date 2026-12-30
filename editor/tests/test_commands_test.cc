#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

#include "moengine/core/job_system.h"
#include "moengine/core/json.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/editor.h"
#include "moengine/editor/log_history.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;
using testing::StartsWith;

constexpr std::string_view kPlayer = R"(
local Player = {}
function Player:on_start() self.jumps, self.moved, self.frames = 0, 0, 0 end
function Player:on_update()
  self.frames = self.frames + 1
  if Input.is_pressed("jump") then self.jumps = self.jumps + 1 end
  if Input.is_pressed("break") then error("broken") end
  if Input.is_pressed("quit") then App.quit() end
  self.moved = Input.axis("move")
end
return Player)";

class TestCommandsTest : public testing::Test {
 protected:
  TestCommandsTest() {
    logger_.AddSink(log_);
    const std::u8string directory =
        (directory_.path() / "game").generic_u8string();
    Run("project.create",
        {{"directory", std::string(directory.begin(), directory.end())},
         {"name", "game"}});
    Run("project.set_settings",
        {{"settings",
          {{"input",
            {{"actions",
              {{"jump", {"Space"}}, {"break", {"B"}}, {"quit", {"Q"}}}},
             {"axes", {{"move", {{"positive", {"D"}}}}}}}}}}});
    const Json written =
        Run("script.write", {{"path", "player.lua"}, {"text", kPlayer}});
    Run("entity.create",
        {{"name", "player"},
         {"components",
          {{"Script", {{"scripts", {{{"script", written["script"]}}}}}}}}});
    Run("scene.save");
  }

  Json Run(std::string_view command, const Json& parameters = Json::object()) {
    const StatusOr<Json> result = editor_.Run(command, parameters, "test");
    EXPECT_EQ(result.status(), OkStatus()) << command << " " << parameters;
    return result.ok() ? *result : Json::object();
  }
  void Write(const std::string& path, const std::string& text) {
    Run("script.write", {{"path", path}, {"text", text}});
  }
  // Runs `body` as the only test. Returns its result.
  Json RunBody(const std::string& body) {
    Write("a_test.lua", "return { a = function(t)\n" + body + "\nend }");
    const Json report = Run("test.run");
    EXPECT_THAT(report["results"], SizeIs(1));
    EXPECT_EQ(report["passed"], report["results"][0]["passed"]);
    return report["results"][0];
  }
  void ExpectPass(const std::string& body) {
    const Json result = RunBody(body);
    EXPECT_EQ(result["passed"], true) << result["message"];
    EXPECT_EQ(result["message"], "");
  }
  std::string FailureOf(const std::string& body) {
    const Json result = RunBody(body);
    EXPECT_EQ(result["passed"], false) << body;
    return result["message"].get<std::string>();
  }

  TempDir directory_;
  Logger logger_;
  std::shared_ptr<LogHistory> log_ = std::make_shared<LogHistory>(1000);
  JobSystem jobs_{1};
  Editor editor_{{.logger = &logger_,
                  .log = log_.get(),
                  .jobs = &jobs_,
                  .create_renderer = {}}};
};

TEST_F(TestCommandsTest, RunsTheGameWhenTheTestSaysSo) {
  const Json result = RunBody(R"(
    local player = Scene.find("player")
    t:step()
    local script = player:script("player")
    t:equal(script.frames, 1)
    t:step(10)
    t:equal(script.frames, 11)
    t:tap("jump")
    t:tap("jump", 3)
    t:equal(script.jumps, 2)
    t:equal(script.frames, 17)
    t:press("Space") t:step(2) t:release("Space") t:step()
    t:equal(script.jumps, 3)
    t:axis("move", 0.5) t:step()
    t:equal(script.moved, 0.5)
    t:check(not t:has_quit())
    t:tap("quit")
    t:check(t:has_quit()))");
  EXPECT_EQ(result["passed"], true) << result["message"];
  EXPECT_EQ(result["test"], "a");
  EXPECT_EQ(result["file"], "a_test.lua");
  EXPECT_EQ(result["frames"], 22);
}

TEST_F(TestCommandsTest, TellsWhatIsWrongAndWhere) {
  EXPECT_THAT(FailureOf("t:equal(1, 2)"),
              StartsWith("a_test.lua:2: expected 2, but got 1"));
  EXPECT_THAT(FailureOf("t:equal('a', 'b', 'the name')"),
              StartsWith("a_test.lua:2: the name: expected \"b\", but got "
                         "\"a\""));
  EXPECT_THAT(FailureOf("t:equal({ 1, { x = 3 } }, { 1, { x = 4 } })"),
              HasSubstr("expected 4, but got 3 at [2][\"x\"]"));
  EXPECT_THAT(FailureOf("t:equal({ 1, 2 }, { 1 })"),
              HasSubstr("expected nil, but got 2 at [2]"));
  EXPECT_THAT(FailureOf("local a, b = {}, {} a.a = a b.a = b t:equal(a, b)"),
              HasSubstr("expected table"));
  EXPECT_THAT(FailureOf("t:near(1, 1.1)"), StartsWith("a_test.lua:2: "));
  EXPECT_THAT(FailureOf("t:near(0 / 0, 1)"), HasSubstr("expected 1"));
  EXPECT_THAT(FailureOf("t:near(Vec3(1, 2, 3), Vec3(1, 2, 4), 0.5)"),
              HasSubstr("within 0.5"));
  EXPECT_THAT(FailureOf("t:near(nil, 1)"), HasSubstr("but got nil"));
  EXPECT_THAT(FailureOf("t:check(false)"),
              StartsWith("a_test.lua:2: the check failed"));
  EXPECT_THAT(FailureOf("t:check(nil, 'no')"), StartsWith("a_test.lua:2: no"));
  EXPECT_THAT(FailureOf("local x = nil\nx.y = 1"), StartsWith("a_test.lua:3:"));
  // Not a mistake in the engine, so that it must survive any text.
  EXPECT_THAT(FailureOf("error('\\xff')"), HasSubstr("?"));
  FailureOf("error({})");
}

TEST_F(TestCommandsTest, ComparesWhatIsEqual) {
  ExpectPass(R"(
    t:equal({ 1, { x = "a" } }, { 1, { x = "a" } })
    t:equal(Vec3(1, 2, 3), Vec3(1, 2, 3))
    t:equal(nil, nil)
    t:near(1, 1.0005)
    t:near(Vec3(1, 2, 3), Vec3(1, 2, 3.4), 0.5)
    t:check(1))");
}

TEST_F(TestCommandsTest, ExplainsMistakesInCalls) {
  EXPECT_THAT(FailureOf("t:tap('jmp')"),
              StartsWith("a_test.lua:2: there is no action or button"));
  EXPECT_THAT(FailureOf("t:axis('mve', 1)"), HasSubstr("no axis"));
  EXPECT_THAT(FailureOf("t:axis('move', 2)"), HasSubstr("from -1 to 1"));
  EXPECT_THAT(FailureOf("t:axis('move')"), HasSubstr("from -1 to 1"));
  EXPECT_THAT(FailureOf("t:press()"), HasSubstr("expected a name"));
  EXPECT_THAT(FailureOf("t:step(0)"), HasSubstr("from 1 to"));
  EXPECT_THAT(FailureOf("t:step(1.5)"), HasSubstr("whole number"));
  EXPECT_THAT(FailureOf("t:load('scenes/none')"), StartsWith("a_test.lua:2:"));
  EXPECT_THAT(FailureOf("t:tap('quit') t:step()"),
              HasSubstr("the game has ended"));
  EXPECT_THAT(FailureOf("coroutine.yield()"), HasSubstr("coroutine.yield"));
  EXPECT_THAT(FailureOf("while true do end"), HasSubstr("runs too long"));
  EXPECT_THAT(FailureOf("coroutine.yield({ kind = 'passed' })"),
              HasSubstr("coroutine.yield"));
  // Not even with one that belongs to the engine.
  for (const std::string change :
       {"kind = nil", "kind = 5", "kind = 'failed'"}) {
    FailureOf(
        "local _, request = coroutine.resume(coroutine.create("
        "function() t:step() end))\nrequest." +
        change + "\ncoroutine.yield(request)");
  }
  // They can be caught, like other errors.
  ExpectPass("t:check(not pcall(function() t:tap('jmp') end))");
}

TEST_F(TestCommandsTest, FailsForErrorsOfTheGame) {
  const std::string message = FailureOf("t:tap('break')");
  EXPECT_THAT(message, StartsWith("the game logged an error: "));
  EXPECT_THAT(message, HasSubstr("broken"));
  EXPECT_THAT(FailureOf("t:tap('break') t:check(false, 'mine')"),
              testing::AllOf(HasSubstr("mine"), HasSubstr("broken")));
  // Those before do not count, nor do warnings.
  ExpectPass("t:step() Log.warn('careful')");
}

TEST_F(TestCommandsTest, SeparatesTests) {
  Write("shared.lua", "return { count = 0 }");
  const std::string count = R"(function(t)
    local shared = require("shared")
    shared.count = shared.count + 1
    t:equal(shared.count, 1)
    t:step()
    t:tap("jump")
    t:equal(Scene.find("player"):script("player").jumps, 1)
    Scene.find("player"):destroy()
  end)";
  Write("tests/b_test.lua",
        "return { one = " + count + ", two = " + count + ", data = 5 }");
  Write("c_test.lua", "return { one = function() end }");

  // Nor do they change the game or the scene that are open.
  Run("play.start");
  Run("play.step", {{"frames", 5}});
  const Json report = Run("test.run");
  EXPECT_EQ(report["passed"], true) << report;
  EXPECT_EQ(report["passed_count"], 3);
  EXPECT_EQ(Run("play.state")["frame"], 5);
  EXPECT_EQ(Run("play.state")["entity_count"], 4);
  EXPECT_EQ(Run("scene.state")["is_modified"], false);

  EXPECT_THAT(Run("test.run", {{"file", "tests/b_test.lua"}})["results"],
              SizeIs(2));
  EXPECT_THAT(Run("test.run", {{"test", "one"}})["results"], SizeIs(2));
  EXPECT_THAT(
      Run("test.run", {{"file", "c_test.lua"}, {"test", "one"}})["results"],
      SizeIs(1));
}

TEST_F(TestCommandsTest, LoadsScenes) {
  Run("scene.create", {{"path", "scenes/other.scene.json"}});
  Run("entity.create", {{"name", "only here"}});
  Run("scene.save");
  ExpectPass(R"(
    t:check(not Scene.find("only here"))
    t:load("scenes/other")
    t:check(Scene.find("only here"))
    t:step(2))");
}

TEST_F(TestCommandsTest, ReportsFilesWithErrors) {
  EXPECT_THAT(
      editor_.Run("test.run", Json::object(), "test").status().message(),
      HasSubstr("the project has no tests"));
  Write("a_test.lua", "return 5");
  Write("b_test.lua", "error('early')");
  Write("c_test.lua", "return { fine = function() end }");
  const Json report = Run("test.run");
  EXPECT_EQ(report["passed"], false);
  EXPECT_EQ(report["failed_count"], 2);
  EXPECT_EQ(report["passed_count"], 1);
  EXPECT_THAT(report["results"][0]["message"].get<std::string>(),
              HasSubstr("must return a table"));
  EXPECT_THAT(report["results"][1]["message"].get<std::string>(),
              HasSubstr("early"));
  EXPECT_THAT(report["not_run"], IsEmpty());

  for (const Json& wrong : {Json{{"file", "none_test.lua"}},
                            Json{{"file", "c_test.lua"}, {"test", "none"}},
                            Json{{"file", "player.lua"}}}) {
    EXPECT_EQ(editor_.Run("test.run", wrong, "test").status().code(),
              StatusCode::kNotFound);
  }
  Run("project.set_settings", {{"settings", {{"start_scene", nullptr}}}});
  EXPECT_THAT(
      editor_.Run("test.run", Json::object(), "test").status().message(),
      HasSubstr("start scene"));
}

TEST_F(TestCommandsTest, StopsInTime) {
  Write("a_test.lua",
        "return { long = function(t) t:step(36000) end, "
        "short = function() end }");
  Editor hasty({.logger = &logger_,
                .log = log_.get(),
                .jobs = &jobs_,
                .create_renderer = {},
                .test_time_limit = std::chrono::milliseconds(30)});
  ASSERT_EQ(hasty.OpenProject(directory_.path() / "game"), OkStatus());
  const StatusOr<Json> report = hasty.Run("test.run", Json::object(), "test");
  ASSERT_EQ(report.status(), OkStatus());
  EXPECT_EQ((*report)["passed"], false);
  EXPECT_EQ((*report)["failed_count"], 0);
  EXPECT_EQ((*report)["not_run"],
            Json({"a_test.lua: long", "a_test.lua: short"}));
}

TEST_F(TestCommandsTest, TestsTheShowcase) {
  // A copy, because importing writes to the project.
  const std::filesystem::path copy = directory_.path() / "showcase";
  std::filesystem::copy(MOENGINE_SHOWCASE_DIRECTORY, copy,
                        std::filesystem::copy_options::recursive);
  ASSERT_EQ(editor_.OpenProject(copy), OkStatus());
  const Json report = Run("test.run");
  EXPECT_EQ(report["passed"], true) << report;
  EXPECT_EQ(report["passed_count"], 3);
  const Json validation = Run("project.validate");
  EXPECT_EQ(validation["is_valid"], true) << validation;
}

}  // namespace
}  // namespace moengine
