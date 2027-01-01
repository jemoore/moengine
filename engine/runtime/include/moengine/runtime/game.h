// A game: all parts of the engine, put together.

#ifndef MOENGINE_RUNTIME_GAME_H_
#define MOENGINE_RUNTIME_GAME_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "moengine/audio/audio_mixer.h"
#include "moengine/core/file_system.h"
#include "moengine/core/job_system.h"
#include "moengine/core/log.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/platform/input.h"
#include "moengine/runtime/asset_store.h"
#include "moengine/runtime/engine.h"
#include "moengine/runtime/project_settings.h"
#include "moengine/runtime/render_system.h"
#include "moengine/scene/component_registry.h"
#include "moengine/script/script_runner.h"

namespace moengine {

// All component types of the engine.
void RegisterEngineComponents(ComponentRegistry& components);

// What a game can do with its window. Any of these may be missing.
struct GameWindow {
  std::function<Vec2()> size;  // In pixels.
  std::function<void(bool)> set_cursor_locked;
  std::function<void(const std::string&)> set_title;
  std::function<void(bool)> set_fullscreen;
};

// Runs the same way with a window, in an editor, or without both for tests and
// agents. Not thread-safe.
class Game {
 public:
  // Returns the text of a scene file, such as "scenes/main.scene.json".
  using SceneReader = std::function<StatusOr<std::string>(std::string_view)>;

  struct Options {
    // These must outlive the game. All but the last two are required.
    const ComponentRegistry* components = nullptr;
    Logger* logger = nullptr;
    AssetStore* assets = nullptr;
    JobSystem* jobs = nullptr;
    const FileSystem* user_files = nullptr;  // See SaveData.

    SceneReader read_scene;  // Required.
    ProjectSettings settings;
    GameWindow window;
    RenderSystem::Draw draw;  // Nothing is drawn without it.
    // See AudioMixer::Options.
    bool open_audio_device = false;
    uint64_t seed = 0;  // For random numbers in scripts.
  };

  // Starts with an empty scene.
  explicit Game(Options options);
  ~Game();
  Game(const Game&) = delete;
  Game& operator=(const Game&) = delete;

  // The path may be without ".scene.json". Not while a frame runs.
  Status LoadScene(std::string_view path);
  // Of the current scene. Empty if it does not come from a file.
  const std::string& scene_path() const;

  // As for Engine. Do nothing after the game has quit.
  Status Tick(Duration real_delta);
  Status Step(int count);

  // See Engine::Redraw.
  Status Redraw();

  // Whether a script wants the game to end.
  bool has_quit() const;

  Input& input();
  Engine& engine();
  ScriptRunner& scripts();

  AudioMixer& mixer();

  // Uses changed files from the next frame on.
  Status ReloadAsset(const AssetRef& asset);

 private:
  class Impl;
  const std::unique_ptr<Impl> impl_;
};

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_GAME_H_
