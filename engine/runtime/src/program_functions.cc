#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "game_functions.h"
#include "moengine/runtime/fixed_clock.h"
#include "moengine/script/script_json.h"

namespace moengine {
namespace {

Status Invalid(std::string message) {
  return Status(StatusCode::kInvalidArgument, std::move(message));
}

void RegisterTime(FunctionRegistry& f, Engine& engine) {
  f.Add("Time.now", {}, "Seconds of game time since the game started.",
        [&engine] { return engine.time().now; });
  f.Add("Time.delta", {}, "Seconds since the last frame or fixed step.",
        [&engine] { return engine.time().delta; });
  f.Add("Time.fixed_delta", {}, "Seconds between two fixed steps.",
        [] { return kFixedDelta; });
  f.Add("Time.frame", {}, "How many frames there were before this one.",
        [&engine] { return engine.time().frame; });
  f.AddProperty(
      "Time.scale",
      "How fast the game goes, from 0 to 10. With 0, only on_update is called, "
      "with a time of 0.",
      [&engine] { return engine.time_scale(); },
      [&engine](double scale) -> Status {
        if (!(scale >= 0 && scale <= kMaxTimeScale)) {
          return Invalid("the scale must be from 0 to 10");
        }
        engine.SetTimeScale(scale);
        return OkStatus();
      });
}

// The same on all platforms, unlike the distributions of the standard library.
double UnitNumber(std::mt19937_64& random) {
  return static_cast<double>(random() >> 11) * 0x1p-53;
}

// Below `count`, or any number if that is 0.
uint64_t NumberBelow(std::mt19937_64& random, uint64_t count) {
  if (count == 0) return random();
  // Without the last incomplete range, which would favor low numbers.
  const uint64_t limit = UINT64_MAX - UINT64_MAX % count;
  uint64_t number = random();
  while (number >= limit) number = random();
  return number % count;
}

void RegisterRandom(FunctionRegistry& f, std::mt19937_64& random) {
  f.Add("Random.seed", {"seed"},
        "Starts the sequence that belongs to a number. Exported games begin "
        "with another one each time. In the editor and in tests, it is always "
        "the same, so that everything can be repeated.",
        [&random](int64_t seed) { random.seed(static_cast<uint64_t>(seed)); });
  f.Add("Random.range", {"a", "b"}, "A number from `a` up to `b`.",
        [&random](double a, double b) -> StatusOr<double> {
          if (!(a <= b) || !std::isfinite(a) || !std::isfinite(b)) {
            return Invalid("`a` must not be larger than `b`");
          }
          const double share = UnitNumber(random);
          return std::clamp(a * (1 - share) + b * share, a, b);
        });
  f.Add("Random.int", {"a", "b"}, "A whole number from `a` to `b`.",
        [&random](int64_t a, int64_t b) -> StatusOr<int64_t> {
          if (a > b) return Invalid("`a` must not be larger than `b`");
          // Unsigned numbers wrap around.
          const uint64_t count =
              static_cast<uint64_t>(b) - static_cast<uint64_t>(a) + 1;
          return static_cast<int64_t>(static_cast<uint64_t>(a) +
                                      NumberBelow(random, count));
        });
  f.Add(
      "Random.pick", {"list"}, "One of the values in a list.",
      [&random](const std::vector<ScriptValue>& list) -> StatusOr<ScriptValue> {
        if (list.empty()) return Invalid("the list is empty");
        return list[NumberBelow(random, list.size())];
      });
}

void RegisterSave(FunctionRegistry& f, SaveData& save) {
  f.Add("Save.set", {"key", "value"},
        "Remembers a value after the game ends: a number, text, boolean, or a "
        "list or table of them. Nil deletes it.",
        [&save](const std::string& key, const ScriptValue& value) -> Status {
          MO_ASSIGN_OR_RETURN(Json json, JsonFromScript(value));
          return save.Set(key, std::move(json));
        });
  f.Add("Save.get", {"key", "default"},
        "What was saved, or `default` if there is nothing.",
        [&save](const std::string& key, const ScriptValue& otherwise) {
          const Json* const value = save.Get(key);
          return value ? ScriptFromJson(*value) : otherwise;
        });
  f.Add("Save.delete", {"key"}, "Deletes a value, if there is one.",
        [&save](const std::string& key) { save.Delete(key); });
}

void RegisterLog(FunctionRegistry& f, Logger& logger) {
  f.Add("Log.info", {"message"}, "Writes to the log.",
        [&logger](const std::string& message) {
          logger.Info("script", message);
        });
  f.Add("Log.warn", {"message"}, "Writes a warning to the log.",
        [&logger](const std::string& message) {
          logger.Warning("script", message);
        });
  f.Add("Log.error", {"message"},
        "Writes an error to the log. The script goes on.",
        [&logger](const std::string& message) {
          logger.Error("script", message);
        });
}

void RegisterAssets(FunctionRegistry& f, const GameParts& game) {
  f.Add("Assets.exists", {"path"},
        "Whether there is an asset, such as \"prefabs/explosion\".",
        [assets = game.assets](const std::string& path) {
          return assets->Find(path).ok();
        });
  f.Add("Assets.preload", {"paths", "on_done"},
        "Loads assets, and those that they use, so that the game need not wait "
        "when it uses them. Then calls `on_done`, unless the script has ended. "
        "They stay in memory during this scene and the next one.",
        [assets = game.assets, scripts = game.scripts](
            const std::vector<std::string>& paths,
            const std::optional<ScriptFunction>& on_done) -> Status {
          std::vector<AssetRef> found;
          for (const std::string& path : paths) {
            MO_ASSIGN_OR_RETURN(found.emplace_back(), assets->Find(path));
          }
          assets->Preload(
              found, on_done ? scripts->CallLater(*on_done) : [] {});
          return OkStatus();
        });
}

std::string PlatformName() {
#if defined(_WIN32)
  return "windows";
#elif defined(__APPLE__)
  return "macos";
#else
  return "linux";
#endif
}

void RegisterApp(FunctionRegistry& f, const GameParts& game) {
  f.Add("App.quit", {}, "Ends the game after this frame.",
        [&game] { game.quit(); });
  f.Add("App.version", {}, "The version of the game, from its project.",
        [&game] { return game.version; });
  f.Add("App.platform", {}, "\"windows\", \"linux\" or \"macos\".",
        [] { return PlatformName(); });
  f.Add("App.set_window_title", {"title"}, "Changes the title of the window.",
        [&window = game.window](const std::string& title) {
          if (window.set_title) window.set_title(title);
        });
  f.Add("App.set_fullscreen", {"fullscreen"},
        "Whether the game fills the whole screen.",
        [&window = game.window](bool fullscreen) {
          if (window.set_fullscreen) window.set_fullscreen(fullscreen);
        });
}

void RegisterScenes(FunctionRegistry& f, const GameParts& game) {
  f.Add("Scene.load", {"scene"},
        "Replaces the scene after this frame by another one, such as "
        "\"scenes/level2\". Fails if it cannot be loaded.",
        [&game](const std::string& path) { return game.load_scene(path); });
  f.Add("Scene.reload", {}, "Starts the current scene again after this frame.",
        [&game]() -> Status {
          const std::string path = game.current_scene();
          if (!path.empty()) return game.load_scene(path);
          return Status(StatusCode::kFailedPrecondition,
                        "the scene does not come from a file");
        });
  f.Add("Scene.current", {},
        "The path of the current scene, or nil if it does not come from a "
        "file.",
        [&game]() -> std::optional<std::string> {
          std::string path = game.current_scene();
          if (path.empty()) return std::nullopt;
          return path;
        });
}

}  // namespace

void RegisterProgramFunctions(FunctionRegistry& f, const GameParts& game,
                              std::mt19937_64& random) {
  RegisterTime(f, *game.engine);
  RegisterRandom(f, random);
  RegisterSave(f, *game.save);
  RegisterLog(f, *game.logger);
  RegisterAssets(f, game);
  RegisterApp(f, game);
  RegisterScenes(f, game);
}

}  // namespace moengine
