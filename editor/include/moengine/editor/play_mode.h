// Runs the game inside the editor.

#ifndef MOENGINE_EDITOR_PLAY_MODE_H_
#define MOENGINE_EDITOR_PLAY_MODE_H_

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "moengine/core/job_system.h"
#include "moengine/core/log.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/editor/project.h"
#include "moengine/renderer/render_scene.h"
#include "moengine/renderer/renderer.h"
#include "moengine/runtime/asset_store.h"
#include "moengine/runtime/engine.h"
#include "moengine/runtime/game.h"
#include "moengine/scene/component_registry.h"

namespace moengine {

// The game gets a copy of the edited scene, so playing cannot change it. Also
// draws pictures, of the game and of the edited scene. Not thread-safe.
class PlayMode {
 public:
  struct Options {
    // All are required, and must outlive this.
    Project* project = nullptr;
    const ComponentRegistry* components = nullptr;
    Logger* logger = nullptr;
    JobSystem* jobs = nullptr;
    // Called when the first picture is needed, because not every computer can
    // draw. Without it, there are no pictures.
    std::function<StatusOr<std::unique_ptr<Renderer>>(Renderer::Options)>
        create_renderer;
    // Used instead of a renderer of its own, if set. Must outlive this, and
    // load assets of the project.
    Renderer* renderer = nullptr;
    // Whether someone calls Update, so that SetRealTime works.
    bool interactive = false;
    // Whether games in real time are heard.
    bool open_audio_device = false;
  };

  struct Start {
    std::string scene_path;
    std::optional<std::string> scene_text;  // Used instead of the file.
    Vec2 screen_size = Vec2(1280, 720);
    uint64_t seed = 0;  // For random numbers in scripts.
  };

  struct StepTimes {
    int frames = 0;
    std::chrono::duration<double, std::milli> total{};
    std::chrono::duration<double, std::milli> longest{};
    std::vector<SystemTime> systems;  // Of all frames together.
  };

  explicit PlayMode(Options options);
  ~PlayMode();
  PlayMode(const PlayMode&) = delete;
  PlayMode& operator=(const PlayMode&) = delete;

  // Ends a game that runs already. If this fails, none runs.
  Status Begin(const Start& start);
  void End();

  // Null if none runs.
  Game* game() const { return game_.get(); }
  // What it was started with.
  const Start& start() const { return start_; }

  // Runs up to `frames` frames as Game::Step does. Stops early when the game
  // quits, or after `time_limit`. Tells how many there were and how long they
  // took.
  StatusOr<StepTimes> Step(int frames, std::chrono::milliseconds time_limit);
  // Whether Update lets time pass, as it does in the exported game. Fails if
  // no game runs, or if this is not interactive.
  Status SetRealTime(bool real_time);
  bool is_real_time() const { return is_real_time_; }
  // Call once per frame with the time since the last one. If the game fails,
  // logs why and stops time.
  void Update(std::chrono::nanoseconds real_delta);
  // Whether the game wants the mouse pointer hidden and held.
  bool wants_cursor_locked() const { return wants_cursor_locked_; }

  // Of the last call of Step, or of a recent half second in real time.
  const StepTimes& last_times() const { return last_times_; }

  // What the running game shows. It must be running.
  RenderScene GamePicture() const;
  StatusOr<RenderedImage> Draw(const RenderScene& scene, uint32_t width,
                               uint32_t height);
  // Null before the first picture.
  const Renderer* renderer() const {
    return options_.renderer ? options_.renderer : own_renderer_.get();
  }

  // Imports changed files. The game and pictures use them from then on.
  Status RefreshAssets();

 private:
  // Adds the frame that the game has just completed.
  void AddFrame(std::chrono::nanoseconds time, StepTimes& times) const;
  void UpdateAssetList();
  // Creates one if there is none.
  StatusOr<Renderer*> GetRenderer();

  const Options options_;
  AssetStore assets_;
  std::unique_ptr<Renderer> own_renderer_;

  Start start_;
  std::unique_ptr<Game> game_;
  bool is_real_time_ = false;
  bool wants_cursor_locked_ = false;
  std::optional<RenderScene> last_drawn_;
  StepTimes last_times_;
  // In real time: what will be the next last_times_.
  StepTimes current_times_;
  std::chrono::nanoseconds measured_{};
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_PLAY_MODE_H_
