#include "moengine/editor/play_commands.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "moengine/core/json.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/editor/editor_session.h"
#include "moengine/platform/input.h"
#include "moengine/reflect/suggest.h"
#include "moengine/scene/scene_file.h"
#include "scene_queries.h"

namespace moengine {
namespace {

// Of game time: one minute.
constexpr int kMaxFrames = 3600;
// Agents give up on a command after some time, often a minute.
constexpr std::chrono::seconds kStepTimeLimit(45);
constexpr size_t kLogsPerStep = 50;

StatusOr<Game*> RunningGame(const PlayMode& play) {
  if (Game* const game = play.game()) return game;
  return Status(StatusCode::kFailedPrecondition,
                "the game does not run; use play.start first");
}

// ---- Logs ----------------------------------------------------------------

struct LogLine {
  uint32_t number = 0;
  LogLevel level = LogLevel::kInfo;
  std::string category;
  std::string message;
  Json fields = Json::object();
};
struct LogRequest {
  uint32_t after = 0;
  LogLevel min_level = LogLevel::kInfo;
  std::string category;
  int limit = 100;
};
struct LogResult {
  std::vector<LogLine> entries;
  bool has_more = false;
};

// Text from outside of our code, such as file names of the system.
std::string ValidUtf8(const std::string& text) {
  if (WriteJson(text, JsonStyle::kCompact).ok()) return text;
  std::string ascii = text;
  for (char& c : ascii) {
    if (static_cast<unsigned char>(c) >= 0x80) c = '?';
  }
  return ascii;
}

LogResult ReadLog(const LogHistory& log, const LogHistory::Filter& filter,
                  size_t limit) {
  const LogHistory::Page page = log.Read(filter, limit);
  LogResult result{.entries = {}, .has_more = page.has_more};
  for (const auto& [number, entry] : page.entries) {
    LogLine line{.number = number,
                 .level = entry.level,
                 .category = ValidUtf8(entry.category),
                 .message = ValidUtf8(entry.message)};
    for (const LogField& field : entry.fields) {
      line.fields[ValidUtf8(field.key)] = ValidUtf8(field.value);
    }
    result.entries.push_back(std::move(line));
  }
  return result;
}

void RegisterLogCommands(CommandRegistry& registry, const LogHistory& log) {
  TypeRegistry& types = registry.types();
  types.Enum<LogLevel>("LogLevel")
      .Value("debug", LogLevel::kDebug)
      .Value("info", LogLevel::kInfo)
      .Value("warning", LogLevel::kWarning)
      .Value("error", LogLevel::kError);
  types.Struct<LogLine>("LogLine")
      .Field("number", &LogLine::number)
      .Field("level", &LogLine::level)
      .Field("category", &LogLine::category)
      .Field("message", &LogLine::message)
      .Field("fields", &LogLine::fields);
  types.Struct<LogRequest>("LogRequest")
      .Field("after", &LogRequest::after)
      .Doc("Only entries with a higher number than this.")
      .Field("min_level", &LogRequest::min_level)
      .Field("category", &LogRequest::category)
      .Doc("Such as \"script\". Everything if empty.")
      .Field("limit", &LogRequest::limit)
      .Range(1, 1000);
  types.Struct<LogResult>("LogResult")
      .Field("entries", &LogResult::entries)
      .Doc("Oldest first.")
      .Field("has_more", &LogResult::has_more)
      .Doc("To read on, use the last number as `after`.");
  registry.AddGlobal<LogRequest, LogResult>(
      "log.read", CommandKind::kRead,
      "Returns messages of the editor, the game and its scripts.",
      [&log](const LogRequest& request) -> StatusOr<LogResult> {
        return ReadLog(log,
                       {.after = request.after,
                        .min_level = request.min_level,
                        .category = request.category},
                       static_cast<size_t>(request.limit));
      });
}

// ---- Playing -------------------------------------------------------------

struct PlayStartRequest {
  std::string scene;
  int width = 1280;
  int height = 720;
  uint32_t seed = 0;
};
struct PlayState {
  bool is_running = false;
  std::string scene;
  uint32_t frame = 0;
  float time = 0;
  bool has_quit = false;
  int entity_count = 0;
};
struct StepRequest {
  int frames = 1;
};
struct StepResult {
  int frames = 0;
  PlayState state;
  std::vector<LogLine> log;
  bool has_more_log = false;
};
struct EvalRequest {
  std::string code;
};
struct EvalResult {
  // An object, because fields cannot be just any JSON.
  Json result = Json::object();
};
struct ScriptState {
  AssetRef script;
  bool has_failed = false;
  Json fields = Json::object();
};
struct GameEntity {
  EntityDetails entity;
  std::vector<ScriptState> scripts;
};
struct GameEntityRequest {
  EntityId entity;
};

PlayState StateOf(const PlayMode& play) {
  Game* const game = play.game();
  if (!game) return {};
  const GameTime& time = game->engine().time();
  return {.is_running = true,
          .scene = game->scene_path(),
          .frame = static_cast<uint32_t>(game->engine().frames()),
          .time = static_cast<float>(time.now),
          .has_quit = game->has_quit(),
          .entity_count = static_cast<int>(game->engine().scene().size())};
}

StatusOr<PlayState> StartPlaying(PlayMode& play, EditorSession& session,
                                 const PlayStartRequest& request) {
  PlayMode::Start start;
  start.scene_path = request.scene;
  if (start.scene_path.empty() || start.scene_path == session.scene_path()) {
    start.scene_path = session.scene_path().empty() ? "unsaved.scene.json"
                                                    : session.scene_path();
    MO_ASSIGN_OR_RETURN(start.scene_text, WriteScene(session.scene()));
  }
  start.screen_size = Vec2(request.width, request.height);
  start.seed = request.seed;
  MO_RETURN_IF_ERROR(session.RefreshAssets());
  MO_RETURN_IF_ERROR(play.Begin(start));
  return StateOf(play);
}

// Runs `function`, and tells what the log and the game are like after that.
template <typename Function>
StatusOr<StepResult> Report(const PlayMode& play, const LogHistory& log,
                            const Function& function) {
  const uint32_t last_number = log.last_number();
  StepResult result;
  MO_ASSIGN_OR_RETURN(result.frames, function());
  result.state = StateOf(play);
  LogResult lines = ReadLog(
      log, {.after = last_number, .min_level = LogLevel::kInfo, .category = ""},
      kLogsPerStep);
  result.log = std::move(lines.entries);
  result.has_more_log = lines.has_more;
  return result;
}

StatusOr<int> Step(PlayMode& play, int frames) {
  MO_ASSIGN_OR_RETURN(const PlayMode::StepTimes times,
                      play.Step(frames, kStepTimeLimit));
  return times.frames;
}

StatusOr<GameEntity> GetGameEntity(const PlayMode& play,
                                   const GameEntityRequest& request) {
  MO_ASSIGN_OR_RETURN(Game* const game, RunningGame(play));
  const Scene& scene = game->engine().scene();
  MO_ASSIGN_OR_RETURN(const Entity entity, scene.FindById(request.entity));
  GameEntity result;
  MO_ASSIGN_OR_RETURN(result.entity, DescribeEntity(scene, entity));
  for (ScriptRunner::State& state : game->scripts().StatesOf(entity)) {
    result.scripts.push_back({.script = std::move(state.script),
                              .has_failed = state.has_failed,
                              .fields = std::move(state.fields)});
  }
  return result;
}

void RegisterPlayStructs(TypeRegistry& types) {
  types.Struct<PlayStartRequest>("PlayStartRequest")
      .Field("scene", &PlayStartRequest::scene)
      .Doc("The open scene by default, with changes that are not saved.")
      .Field("width", &PlayStartRequest::width)
      .Doc("Of the screen that the game sees, in pixels.")
      .Range(16, 4096)
      .Field("height", &PlayStartRequest::height)
      .Range(16, 4096)
      .Field("seed", &PlayStartRequest::seed)
      .Doc("For random numbers. The same seed and input give the same game.")
      .Range(0, 1e9);
  types.Struct<PlayState>("PlayState")
      .Field("is_running", &PlayState::is_running)
      .Field("scene", &PlayState::scene)
      .Field("frame", &PlayState::frame)
      .Doc("How many have run.")
      .Field("time", &PlayState::time)
      .Doc("Of the game, in seconds.")
      .Field("has_quit", &PlayState::has_quit)
      .Doc("Whether a script has ended the game.")
      .Field("entity_count", &PlayState::entity_count);
  types.Struct<StepRequest>("StepRequest")
      .Field("frames", &StepRequest::frames)
      .Doc("There are 60 per second.")
      .Range(1, kMaxFrames);
  types.Struct<StepResult>("StepResult")
      .Field("frames", &StepResult::frames)
      .Doc(
          "How many have run. Fewer than asked for if the game has quit, or if "
          "it took too long.")
      .Field("state", &StepResult::state)
      .Field("log", &StepResult::log)
      .Doc("What was logged meanwhile.")
      .Field("has_more_log", &StepResult::has_more_log)
      .Doc("The rest is in log.read.");
  types.Struct<EvalRequest>("EvalRequest")
      .Field("code", &EvalRequest::code)
      .Doc(
          "An expression, such as `Scene.find(\"player\"):script(\"player\")."
          "score`, or statements with a `return`.")
      .Required();
  types.Struct<EvalResult>("EvalResult")
      .Field("result", &EvalResult::result)
      .Doc("Has the member `value`.");
  types.Struct<ScriptState>("ScriptState")
      .Field("script", &ScriptState::script)
      .Field("has_failed", &ScriptState::has_failed)
      .Doc("It had an error, which is in the log, and does not run any more.")
      .Field("fields", &ScriptState::fields)
      .Doc("What is in `self`.");
  types.Struct<GameEntity>("GameEntity")
      .Field("entity", &GameEntity::entity)
      .Field("scripts", &GameEntity::scripts);
  types.Struct<GameEntityRequest>("GameEntityRequest")
      .Field("entity", &GameEntityRequest::entity)
      .Required();
}

void RegisterGameCommands(CommandRegistry& registry,
                          const std::unique_ptr<PlayMode>& play,
                          const LogHistory& log) {
  RegisterPlayStructs(registry.types());
  registry.Add<PlayStartRequest, PlayState>(
      "play.start", CommandKind::kAction,
      "Starts the game with a copy of a scene. It only moves on with play.step "
      "or input.sequence. Ends one that runs already.",
      [&play](EditorSession& session, const PlayStartRequest& request) {
        return StartPlaying(*play, session, request);
      });
  registry.Add<NoParameters, PlayState>(
      "play.stop", CommandKind::kAction,
      "Ends the game. The edited scene is as it was.",
      [&play](const EditorSession&,
              const NoParameters&) -> StatusOr<PlayState> {
        play->End();
        return StateOf(*play);
      });
  registry.Add<NoParameters, PlayState>(
      "play.state", CommandKind::kRead, "Tells whether and how the game runs.",
      [&play](const EditorSession&, const NoParameters&)
          -> StatusOr<PlayState> { return StateOf(*play); });
  registry.Add<StepRequest, StepResult>(
      "play.step", CommandKind::kAction,
      "Runs the game for a number of frames, and returns what was logged.",
      [&](const EditorSession&,
          const StepRequest& request) -> StatusOr<StepResult> {
        MO_RETURN_IF_ERROR(RunningGame(*play).status());
        return Report(*play, log, [&] { return Step(*play, request.frames); });
      });
  registry.Add<QueryRequest, EntityList>(
      "play.query", CommandKind::kRead,
      "Finds entities of the running game that match all of the conditions "
      "given.",
      [&play](const EditorSession&,
              const QueryRequest& request) -> StatusOr<EntityList> {
        MO_ASSIGN_OR_RETURN(Game* const game, RunningGame(*play));
        return QueryEntities(game->engine().scene(), request);
      });
  registry.Add<GameEntityRequest, GameEntity>(
      "play.entity", CommandKind::kRead,
      "Returns everything about an entity of the running game, with the values "
      "in its scripts.",
      [&play](const EditorSession&, const GameEntityRequest& request) {
        return GetGameEntity(*play, request);
      });
  registry.Add<EvalRequest, EvalResult>(
      "play.eval", CommandKind::kAction,
      "Runs Lua code in the running game and returns the result. It can use "
      "everything that scripts can, and change the game.",
      [&play](const EditorSession&,
              const EvalRequest& request) -> StatusOr<EvalResult> {
        MO_ASSIGN_OR_RETURN(Game* const game, RunningGame(*play));
        EvalResult result;
        MO_ASSIGN_OR_RETURN(result.result["value"],
                            game->scripts().Evaluate(request.code));
        return result;
      });
}

// ---- Input ---------------------------------------------------------------

struct InputRequest {
  std::string name;
};
struct AxisRequest {
  std::string axis;
  float value = 0;
};
struct MouseRequest {
  std::optional<Vec2> position;
  Vec2 delta = Vec2(0);
  Vec2 scroll = Vec2(0);
};
struct InputStep {
  std::vector<std::string> tap;
  std::vector<std::string> press;
  std::vector<std::string> release;
  Json axes = Json::object();
  int frames = 1;
};
struct SequenceRequest {
  std::vector<InputStep> steps;
};

// An action of the project, or a button.
StatusOr<InputEvent> EventFor(const InputMap& map, const std::string& name,
                              bool down) {
  if (map.actions.contains(name)) {
    return InputEvent(ActionEvent{.action = name, .down = down});
  }
  if (const StatusOr<Button> button = FindButton(name); button.ok()) {
    return InputEvent(ButtonEvent{.button = *button, .down = down});
  }
  std::vector<std::string_view> names;
  names.reserve(map.actions.size() + kButtonCount);
  for (const auto& [action, buttons] : map.actions) names.push_back(action);
  for (size_t i = 0; i < kButtonCount; ++i) {
    names.push_back(ButtonName(static_cast<Button>(i)));
  }
  return Status(StatusCode::kNotFound, "there is no action or button \"" +
                                           name + "\"" +
                                           DidYouMean(name, names));
}

StatusOr<InputEvent> AxisEventFor(const InputMap& map, const std::string& axis,
                                  const Json& value) {
  if (!map.axes.contains(axis)) {
    std::vector<std::string_view> names;
    names.reserve(map.axes.size());
    for (const auto& [name, buttons] : map.axes) names.push_back(name);
    return Status(StatusCode::kNotFound, "the project has no axis \"" + axis +
                                             "\"" + DidYouMean(axis, names));
  }
  if (!value.is_number() || std::abs(value.get<double>()) > 1) {
    return Status(StatusCode::kInvalidArgument,
                  "the value of an axis is a number from -1 to 1");
  }
  return InputEvent(AxisEvent{.axis = axis, .value = value.get<float>()});
}

Status Press(const PlayMode& play, const std::string& name, bool down) {
  MO_ASSIGN_OR_RETURN(Game* const game, RunningGame(play));
  Input& input = game->input();
  MO_ASSIGN_OR_RETURN(const InputEvent event,
                      EventFor(input.map(), name, down));
  return input.Handle(event);
}

struct InputFrames {
  std::vector<InputEvent> before;
  std::vector<InputEvent> after;
  int frames = 1;
};

StatusOr<InputFrames> Prepare(const InputMap& map, const InputStep& step) {
  InputFrames result{.before = {}, .after = {}, .frames = step.frames};
  const auto add = [&](const std::vector<std::string>& names, bool down,
                       std::vector<InputEvent>& events) -> Status {
    for (const std::string& name : names) {
      MO_ASSIGN_OR_RETURN(InputEvent event, EventFor(map, name, down));
      events.push_back(std::move(event));
    }
    return OkStatus();
  };
  MO_RETURN_IF_ERROR(add(step.release, false, result.before));
  MO_RETURN_IF_ERROR(add(step.press, true, result.before));
  MO_RETURN_IF_ERROR(add(step.tap, true, result.before));
  MO_RETURN_IF_ERROR(add(step.tap, false, result.after));
  for (const auto& [axis, value] : step.axes.items()) {
    MO_ASSIGN_OR_RETURN(InputEvent event, AxisEventFor(map, axis, value));
    result.before.push_back(std::move(event));
  }
  return result;
}

StatusOr<StepResult> PlaySequence(PlayMode& play, const LogHistory& log,
                                  const SequenceRequest& request) {
  MO_ASSIGN_OR_RETURN(Game* const game, RunningGame(play));
  Input& input = game->input();
  // Checked before anything happens.
  std::vector<InputFrames> steps;
  int total = 0;
  for (size_t i = 0; i < request.steps.size(); ++i) {
    StatusOr<InputFrames> step = Prepare(input.map(), request.steps[i]);
    if (!step.ok()) {
      return step.status().WithContext("steps[" + std::to_string(i) + "]");
    }
    total += step->frames;
    if (total > kMaxFrames) {
      return Status(StatusCode::kInvalidArgument,
                    "the steps have more than " + std::to_string(kMaxFrames) +
                        " frames together");
    }
    steps.push_back(*std::move(step));
  }
  return Report(play, log, [&]() -> StatusOr<int> {
    const auto begin = std::chrono::steady_clock::now();
    int frames = 0;
    for (const InputFrames& step : steps) {
      for (const InputEvent& event : step.before) {
        MO_RETURN_IF_ERROR(input.Handle(event));
      }
      const auto used = std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - begin);
      MO_ASSIGN_OR_RETURN(
          const PlayMode::StepTimes times,
          play.Step(step.frames, std::max(kStepTimeLimit - used,
                                          std::chrono::milliseconds::zero())));
      frames += times.frames;
      for (const InputEvent& event : step.after) {
        MO_RETURN_IF_ERROR(input.Handle(event));
      }
      if (times.frames < step.frames) break;
    }
    return frames;
  });
}

void RegisterInputCommands(CommandRegistry& registry,
                           const std::unique_ptr<PlayMode>& play,
                           const LogHistory& log) {
  TypeRegistry& types = registry.types();
  types.Struct<InputRequest>("InputRequest")
      .Field("name", &InputRequest::name)
      .Doc(
          "An action of the project, such as \"jump\", or a key or button, "
          "such as \"Space\", \"W\", \"MouseLeft\" or \"GamepadA\".")
      .Required();
  types.Struct<AxisRequest>("AxisRequest")
      .Field("axis", &AxisRequest::axis)
      .Doc("Of the project, such as \"move_x\".")
      .Required()
      .Field("value", &AxisRequest::value)
      .Doc("Stays until it is set again.")
      .Range(-1, 1);
  types.Struct<MouseRequest>("MouseRequest")
      .Field("position", &MouseRequest::position)
      .Doc("Pixels from the top left corner of the screen.")
      .Field("delta", &MouseRequest::delta)
      .Doc("For games that lock the mouse, how far it moves.")
      .Field("scroll", &MouseRequest::scroll);
  types.Struct<InputStep>("InputStep")
      .Field("tap", &InputStep::tap)
      .Doc("Actions or buttons to hold during this step.")
      .Field("press", &InputStep::press)
      .Doc("Those to hold until they are released.")
      .Field("release", &InputStep::release)
      .Field("axes", &InputStep::axes)
      .Doc("Values by name of the axis, such as {\"move_x\": 1}.")
      .Field("frames", &InputStep::frames)
      .Range(1, kMaxFrames);
  types.Struct<SequenceRequest>("SequenceRequest")
      .Field("steps", &SequenceRequest::steps)
      .Doc(
          "Such as [{\"tap\": [\"left\"]}, {\"frames\": 10}, {\"tap\": "
          "[\"drop\"]}]. To tap the same action twice, put a step without it "
          "in between.")
      .Required();

  registry.Add<InputRequest, NoParameters>(
      "input.press", CommandKind::kAction,
      "Holds an action or button until input.release. The game notices with "
      "the next play.step.",
      [&play](const EditorSession&,
              const InputRequest& request) -> StatusOr<NoParameters> {
        MO_RETURN_IF_ERROR(Press(*play, request.name, /*down=*/true));
        return NoParameters();
      });
  registry.Add<InputRequest, NoParameters>(
      "input.release", CommandKind::kAction, "Releases an action or button.",
      [&play](const EditorSession&,
              const InputRequest& request) -> StatusOr<NoParameters> {
        MO_RETURN_IF_ERROR(Press(*play, request.name, /*down=*/false));
        return NoParameters();
      });
  registry.Add<AxisRequest, NoParameters>(
      "input.set_axis", CommandKind::kAction, "Moves an axis of the project.",
      [&play](const EditorSession&,
              const AxisRequest& request) -> StatusOr<NoParameters> {
        MO_ASSIGN_OR_RETURN(Game* const game, RunningGame(*play));
        MO_ASSIGN_OR_RETURN(
            const InputEvent event,
            AxisEventFor(game->input().map(), request.axis, request.value));
        MO_RETURN_IF_ERROR(game->input().Handle(event));
        return NoParameters();
      });
  registry.Add<MouseRequest, NoParameters>(
      "input.move_mouse", CommandKind::kAction,
      "Moves the mouse, or turns its wheel. Click with input.press "
      "\"MouseLeft\".",
      [&play](const EditorSession&,
              const MouseRequest& request) -> StatusOr<NoParameters> {
        MO_ASSIGN_OR_RETURN(Game* const game, RunningGame(*play));
        Input& input = game->input();
        const Vec2 position = request.position.value_or(input.mouse_position());
        // Without a given distance, it is that between the positions.
        const Vec2 delta = request.delta == Vec2(0)
                               ? position - input.mouse_position()
                               : request.delta;
        MO_RETURN_IF_ERROR(
            input.Handle(MouseMoveEvent{.position = position, .delta = delta}));
        MO_RETURN_IF_ERROR(input.Handle(ScrollEvent{.delta = request.scroll}));
        return NoParameters();
      });
  registry.Add<SequenceRequest, StepResult>(
      "input.sequence", CommandKind::kAction,
      "Plays a series of inputs, running the game for the frames of each step. "
      "Returns the same as play.step.",
      [&](const EditorSession&, const SequenceRequest& request) {
        return PlaySequence(*play, log, request);
      });
}

}  // namespace

void RegisterPlayCommands(CommandRegistry& registry,
                          const std::unique_ptr<PlayMode>& play,
                          const LogHistory& log) {
  RegisterLogCommands(registry, log);
  RegisterGameCommands(registry, play, log);
  RegisterInputCommands(registry, play, log);
}

}  // namespace moengine
