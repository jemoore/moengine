#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "asset_files.h"
#include "moengine/assets/cooked_file.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/command_registry.h"
#include "moengine/editor/editor_session.h"
#include "moengine/editor/log_history.h"
#include "moengine/editor/play_commands.h"
#include "moengine/editor/play_mode.h"
#include "moengine/editor/project.h"
#include "moengine/platform/input.h"
#include "moengine/runtime/game.h"
#include "moengine/script/script_runner.h"
#include "moengine/script/script_value.h"
#include "moengine/script/script_vm.h"
#include "play_support.h"

namespace moengine {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::string_view kEnding = "_test.lua";
// Of one t:step. Ten minutes of the game.
constexpr int64_t kMaxStep = 36'000;

struct TestRequest {
  std::string file;
  std::string test;
};
struct TestResult {
  std::string file;
  std::string test;
  bool passed = false;
  std::string message;
  int frames = 0;
};
struct TestReport {
  bool passed = false;
  int passed_count = 0;
  int failed_count = 0;
  std::vector<TestResult> results;
  std::vector<std::string> not_run;
};

// A test is a coroutine. When it needs something of the game, it yields a table
// that says what, and gets the answer as the result. So the game runs while no
// script does, just as it always does.
constexpr std::string_view kDriver = R"lua(
local Test = {}
Test.__index = Test

local requests = setmetatable({}, { __mode = "k" })

-- Called by the functions of Test, so that errors name the line of the test.
local function ask(request)
  requests[request] = true
  local answer = coroutine.yield(request)
  if answer.error then error(answer.error, 3) end
  return answer.value
end

function Test:step(frames)
  ask({ kind = "step", frames = frames or 1 })
end

function Test:load(scene)
  ask({ kind = "load", scene = scene })
end

function Test:press(name)
  ask({ kind = "button", name = name, down = true })
end

function Test:release(name)
  ask({ kind = "button", name = name, down = false })
end

function Test:tap(name, frames)
  ask({ kind = "button", name = name, down = true })
  ask({ kind = "step", frames = frames or 1 })
  ask({ kind = "button", name = name, down = false })
  -- So that the game notices, and the next tap is a new one. It may be the one
  -- that ends the game.
  if not ask({ kind = "has_quit" }) then ask({ kind = "step", frames = 1 }) end
end

function Test:axis(name, value)
  ask({ kind = "axis", name = name, value = value })
end

function Test:has_quit()
  local result = ask({ kind = "has_quit" })
  return result
end

local function show(value)
  if type(value) == "string" then return '"' .. value .. '"' end
  return tostring(value)
end

local function fail(message, text)
  error(message and message .. ": " .. text or text, 3)
end

-- Where two values differ, and what is there. Nil if they are equal.
local function difference(actual, expected, path, depth)
  if actual == expected then return nil end
  if type(actual) ~= "table" or type(expected) ~= "table"
      or getmetatable(actual) or getmetatable(expected) or depth > 30 then
    return path, actual, expected
  end
  for key, value in pairs(expected) do
    local place, a, b =
        difference(actual[key], value, path .. "[" .. show(key) .. "]", depth + 1)
    if place then return place, a, b end
  end
  for key, value in pairs(actual) do
    if expected[key] == nil then
      return path .. "[" .. show(key) .. "]", value, nil
    end
  end
  return nil
end

function Test:check(condition, message)
  if not condition then error(message or "the check failed", 2) end
end

function Test:equal(actual, expected, message)
  local place, a, b = difference(actual, expected, "", 0)
  if place then
    fail(message, "expected " .. show(b) .. ", but got " .. show(a)
        .. (place ~= "" and " at " .. place or ""))
  end
end

function Test:near(actual, expected, tolerance, message)
  tolerance = tolerance or 0.001
  local distance
  if type(actual) == "number" and type(expected) == "number" then
    distance = math.abs(actual - expected)
  else
    local ok, result = pcall(function() return actual:distance(expected) end)
    if not ok then
      fail(message, "expected something near " .. show(expected) .. ", but got "
          .. show(actual))
    end
    distance = result
  end
  -- In this form, so that NaN fails.
  if not (distance <= tolerance) then
    fail(message, "expected " .. show(expected) .. " within " .. show(tolerance)
        .. ", but got " .. show(actual))
  end
end

return function(test)
  local thread = coroutine.create(test)
  local first = setmetatable({}, Test)
  return function(answer)
    local ok, result = coroutine.resume(thread, first or answer)
    first = nil
    if not ok then return { kind = "failed", message = tostring(result) } end
    if coroutine.status(thread) == "dead" then return { kind = "passed" } end
    if type(result) ~= "table" or not requests[result] then
      return { kind = "failed", message = "a test cannot call coroutine.yield" }
    end
    return result
  end
end
)lua";

template <typename T>
StatusOr<T> Argument(const ScriptTable& request, std::string_view name,
                     std::string_view expected) {
  const ScriptValue* const value = request.Find(name);
  if (const T* const found = value ? std::get_if<T>(value) : nullptr) {
    return *found;
  }
  return Status(StatusCode::kInvalidArgument,
                "expected " + std::string(expected) + ", but got " +
                    std::string(value ? TypeNameOf(*value) : "nil"));
}

// Runs one test in its own game.
class TestRun {
 public:
  // The arguments must outlive this.
  TestRun(PlayMode& play, const LogHistory& log, Clock::time_point deadline)
      : play_(play), log_(log), deadline_(deadline) {}

  // Nothing if there was not enough time.
  StatusOr<std::optional<TestResult>> Run(const std::string& file,
                                          const std::string& test,
                                          const ScriptFunction& function) {
    TestResult result{.file = file, .test = test, .message = {}};
    const uint32_t last_number = log_.last_number();
    ScriptVm& vm = play_.game()->scripts().vm();
    MO_ASSIGN_OR_RETURN(const ScriptValue driver, vm.Run(kDriver, "engine"));
    MO_ASSIGN_OR_RETURN(const ScriptValue resume,
                        vm.Call(std::get<ScriptFunction>(driver), {function}));
    ScriptTable answer;
    while (true) {
      const StatusOr<ScriptValue> next =
          vm.Call(std::get<ScriptFunction>(resume), {answer});
      if (!next.ok()) {  // It took too long or too much memory.
        result.message = next.status().message();
        break;
      }
      // A test can get hold of a request and change it.
      const auto* const request = std::get_if<ScriptTable>(&*next);
      const ScriptValue* const found =
          request ? request->Find("kind") : nullptr;
      const auto* const kind =
          found ? std::get_if<std::string>(found) : nullptr;
      if (!kind) {
        result.message = "a test cannot call coroutine.yield";
        break;
      }
      if (*kind == "passed") {
        result.passed = true;
        break;
      }
      if (*kind == "failed") {
        const StatusOr<std::string> message =
            Argument<std::string>(*request, "message", "a message");
        result.message =
            message.ok() ? *message : std::string(message.status().message());
        break;
      }
      answer = {};
      const StatusOr<ScriptValue> value = Do(*kind, *request);
      if (is_out_of_time_) return std::optional<TestResult>();
      if (value.ok()) {
        answer.Set("value", *value);
      } else {
        answer.Set("error", std::string(value.status().message()));
      }
    }
    result.frames = frames_;
    // A script that fails only stops itself, which the test may not notice.
    const std::vector<LogHistory::Numbered> errors =
        log_.Read({.after = last_number,
                   .min_level = LogLevel::kError,
                   .category = {}},
                  1)
            .entries;
    if (!errors.empty()) {
      result.passed = false;
      if (!result.message.empty()) result.message += '\n';
      result.message +=
          "the game logged an error: " + errors.front().entry.message;
    }
    return std::optional(std::move(result));
  }

 private:
  StatusOr<ScriptValue> Do(const std::string& kind,
                           const ScriptTable& request) {
    if (kind == "step") return Step(request);
    if (kind == "has_quit") return ScriptValue(play_.game()->has_quit());
    if (kind == "load") {
      MO_ASSIGN_OR_RETURN(
          const std::string scene,
          Argument<std::string>(request, "scene", "the path of a scene"));
      MO_RETURN_IF_ERROR(play_.game()->LoadScene(scene));
      return ScriptValue();
    }
    Input& input = play_.game()->input();
    MO_ASSIGN_OR_RETURN(const std::string name,
                        Argument<std::string>(request, "name", "a name"));
    if (kind == "axis") {
      MO_ASSIGN_OR_RETURN(const InputEvent event,
                          AxisEventFor(input.map(), name, Number(request)));
      MO_RETURN_IF_ERROR(input.Handle(event));
      return ScriptValue();
    }
    MO_ASSIGN_OR_RETURN(const bool down,
                        Argument<bool>(request, "down", "a boolean"));
    MO_ASSIGN_OR_RETURN(const InputEvent event,
                        EventFor(input.map(), name, down));
    MO_RETURN_IF_ERROR(input.Handle(event));
    return ScriptValue();
  }

  // NaN, which AxisEventFor refuses, if it is not a number.
  static double Number(const ScriptTable& request) {
    const ScriptValue* const value = request.Find("value");
    if (!value) return std::nan("");
    if (const auto* const whole = std::get_if<int64_t>(value)) {
      return static_cast<double>(*whole);
    }
    const auto* const number = std::get_if<double>(value);
    return number ? *number : std::nan("");
  }

  StatusOr<ScriptValue> Step(const ScriptTable& request) {
    MO_ASSIGN_OR_RETURN(
        const int64_t frames,
        Argument<int64_t>(request, "frames", "a whole number of frames"));
    if (frames < 1 || frames > kMaxStep) {
      return Status(
          StatusCode::kInvalidArgument,
          "the number of frames must be from 1 to " + std::to_string(kMaxStep));
    }
    if (play_.game()->has_quit()) {
      return Status(StatusCode::kFailedPrecondition, "the game has ended");
    }
    // Rounded up, so that no other test begins when this one was stopped.
    const auto left = std::max(
        std::chrono::ceil<std::chrono::milliseconds>(deadline_ - Clock::now()),
        std::chrono::milliseconds::zero());
    MO_ASSIGN_OR_RETURN(const PlayMode::StepTimes times,
                        play_.Step(static_cast<int>(frames), left));
    frames_ += times.frames;
    is_out_of_time_ = times.frames < frames && !play_.game()->has_quit();
    return ScriptValue();
  }

  PlayMode& play_;
  const LogHistory& log_;
  const Clock::time_point deadline_;
  int frames_ = 0;
  bool is_out_of_time_ = false;
};

class TestSuite {
 public:
  // The arguments must outlive this.
  TestSuite(const Project& project, PlayMode& play, const LogHistory& log,
            std::chrono::milliseconds time_limit)
      : project_(project),
        play_(play),
        log_(log),
        deadline_(Clock::now() + time_limit) {}

  StatusOr<TestReport> Run(const TestRequest& request) {
    if (project_.settings().start_scene.empty()) {
      return Status(StatusCode::kFailedPrecondition,
                    "tests begin in the start scene, but the project has none; "
                    "use project.set_settings");
    }
    MO_ASSIGN_OR_RETURN(const std::vector<std::string> files,
                        FindFiles(request.file));
    for (const std::string& file : files) {
      MO_RETURN_IF_ERROR(RunFile(file, request.test));
    }
    if (report_.results.empty() && report_.not_run.empty()) {
      return Status(StatusCode::kNotFound,
                    "there is no test \"" + request.test + "\"");
    }
    report_.passed = report_.failed_count == 0 && report_.not_run.empty();
    return std::move(report_);
  }

 private:
  StatusOr<std::vector<std::string>> FindFiles(const std::string& wanted) {
    std::vector<std::string> files;
    for (const AssetInfo* const asset : project_.assets().List()) {
      if (asset->type == AssetType::kScript && asset->path.ends_with(kEnding) &&
          (wanted.empty() || asset->path == wanted)) {
        files.push_back(asset->path);
      }
    }
    if (!files.empty()) return files;
    return Status(StatusCode::kNotFound,
                  wanted.empty()
                      ? "the project has no tests; write one with "
                        "script.write, such as \"tests/score_test.lua\""
                      : "there is no test file \"" + wanted + "\"");
  }

  void Add(TestResult result) {
    // Scripts can make any bytes.
    result.message = ValidUtf8(result.message);
    result.test = ValidUtf8(result.test);
    ++(result.passed ? report_.passed_count : report_.failed_count);
    report_.results.push_back(std::move(result));
  }

  void AddNotRun(std::string file, const std::string& test) {
    report_.not_run.push_back(ValidUtf8(file.append(": ").append(test)));
  }

  // Starts a new game and returns the functions of a file.
  StatusOr<ScriptTable> Begin(const std::string& file,
                              const std::string& text) {
    MO_RETURN_IF_ERROR(play_.Begin(
        {.scene_path = project_.settings().start_scene, .scene_text = {}}));
    MO_ASSIGN_OR_RETURN(ScriptValue module,
                        play_.game()->scripts().vm().Run(text, file));
    if (auto* const table = std::get_if<ScriptTable>(&module)) {
      std::erase_if(table->fields, [](const ScriptField& field) {
        return !std::holds_alternative<ScriptFunction>(field.value);
      });
      if (!table->fields.empty()) return std::move(*table);
    }
    return Status(StatusCode::kInvalidArgument,
                  "the file must return a table with functions, which are the "
                  "tests");
  }

  Status RunFile(const std::string& file, const std::string& wanted) {
    MO_ASSIGN_OR_RETURN(const std::string path, AssetFilePath(file));
    MO_ASSIGN_OR_RETURN(const std::string text,
                        project_.files().ReadFile(path));
    StatusOr<ScriptTable> tests = Begin(file, text);
    if (!tests.ok()) {
      Add({.file = file,
           .test = {},
           .message = std::string(tests.status().message())});
      return OkStatus();
    }
    std::vector<std::string> names;
    for (const ScriptField& field : tests->fields) {
      if (wanted.empty() || field.name == wanted) names.push_back(field.name);
    }
    for (const std::string& name : names) {
      if (Clock::now() >= deadline_) {
        AddNotRun(file, name);
        continue;
      }
      // Each has its own game, so that none depends on another.
      tests = Begin(file, text);
      MO_RETURN_IF_ERROR(tests.status());
      const ScriptValue* const function = tests->Find(name);
      if (!function) {
        Add({.file = file,
             .test = name,
             .message = "the file does not always return the same tests"});
        continue;
      }
      TestRun run(play_, log_, deadline_);
      MO_ASSIGN_OR_RETURN(
          std::optional<TestResult> result,
          run.Run(file, name, std::get<ScriptFunction>(*function)));
      if (result) {
        Add(*std::move(result));
      } else {
        AddNotRun(file, name);
      }
    }
    return OkStatus();
  }

  const Project& project_;
  PlayMode& play_;
  const LogHistory& log_;
  const Clock::time_point deadline_;
  TestReport report_;
};

}  // namespace

void RegisterTestCommands(
    CommandRegistry& registry, const std::unique_ptr<Project>& project,
    const LogHistory& log, std::chrono::milliseconds time_limit,
    std::function<std::unique_ptr<PlayMode>()> create_play_mode) {
  TypeRegistry& types = registry.types();
  types.Struct<TestRequest>("TestRequest")
      .Field("file", &TestRequest::file)
      .Doc("Only this one, such as \"tests/score_test.lua\".")
      .Field("test", &TestRequest::test)
      .Doc("Only tests with this name.");
  types.Struct<TestResult>("TestResult")
      .Field("file", &TestResult::file)
      .Field("test", &TestResult::test)
      .Doc("Empty if the file itself has an error.")
      .Field("passed", &TestResult::passed)
      .Field("message", &TestResult::message)
      .Doc("Why it failed.")
      .Field("frames", &TestResult::frames)
      .Doc("How many the game ran.");
  types.Struct<TestReport>("TestReport")
      .Field("passed", &TestReport::passed)
      .Doc("Whether all tests ran and passed.")
      .Field("passed_count", &TestReport::passed_count)
      .Field("failed_count", &TestReport::failed_count)
      .Field("results", &TestReport::results)
      .Field("not_run", &TestReport::not_run)
      .Doc(
          "There was not enough time for these. Run them by file or name, or "
          "make them shorter.");
  registry.Add<TestRequest, TestReport>(
      "test.run", CommandKind::kAction,
      "Runs the tests of the project, which are in Lua files whose names end "
      "with _test.lua. Each test has its own game, which begins in the start "
      "scene as it was saved. A game started with play.start goes on. See "
      "\"Guide: Testing\" in docs.read.",
      [&project, &log, time_limit, create = std::move(create_play_mode)](
          EditorSession& session,
          const TestRequest& request) -> StatusOr<TestReport> {
        MO_RETURN_IF_ERROR(session.RefreshAssets());
        const std::unique_ptr<PlayMode> play = create();
        return TestSuite(*project, *play, log, time_limit).Run(request);
      });
}

}  // namespace moengine
