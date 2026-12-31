#include "moengine/editor/play_mode.h"

#include <algorithm>
#include <string_view>
#include <utility>
#include <vector>

#include "moengine/core/check.h"

namespace moengine {

PlayMode::PlayMode(Options options)
    : options_(std::move(options)),
      assets_(*options_.logger, options_.jobs, [this](const AssetId& id) {
        return options_.project->assets().Load(id);
      }) {
  UpdateAssetList();
}

PlayMode::~PlayMode() = default;

void PlayMode::UpdateAssetList() {
  std::vector<AssetRef> list;
  for (const AssetInfo* const asset : options_.project->assets().List()) {
    list.push_back({.id = asset->id, .path = asset->path});
  }
  assets_.SetAssets(list);
}

Status PlayMode::Begin(const Start& start) {
  End();
  start_ = start;
  auto game = std::make_unique<Game>(Game::Options{
      .components = options_.components,
      .logger = options_.logger,
      .assets = &assets_,
      .jobs = options_.jobs,
      .read_scene = [this](std::string_view path) -> StatusOr<std::string> {
        if (start_.scene_text && path == start_.scene_path) {
          return *start_.scene_text;
        }
        return options_.project->files().ReadFile(path);
      },
      .settings = options_.project->settings(),
      .window = {.size = [this] { return start_.screen_size; },
                 .set_cursor_locked =
                     [this](bool locked) { wants_cursor_locked_ = locked; },
                 .set_title = {},
                 .set_fullscreen = {}},
      .draw =
          [this](const RenderScene& scene) {
            last_drawn_ = scene;
            return OkStatus();
          },
      .open_audio_device = options_.open_audio_device,
      .seed = start.seed});
  game->mixer().SetFrozen(true);
  MO_RETURN_IF_ERROR(game->LoadScene(start.scene_path));
  game_ = std::move(game);
  return OkStatus();
}

void PlayMode::End() {
  game_.reset();
  last_drawn_.reset();
  last_times_ = {};
  current_times_ = {};
  measured_ = {};
  is_real_time_ = false;
  wants_cursor_locked_ = false;
}

Status PlayMode::SetRealTime(bool real_time) {
  if (!game_) {
    return Status(StatusCode::kFailedPrecondition,
                  "the game does not run; use play.start first");
  }
  if (!options_.interactive) {
    return Status(StatusCode::kFailedPrecondition,
                  "the game only runs by itself in the editor's window; use "
                  "play.step");
  }
  is_real_time_ = real_time;
  current_times_ = {};
  measured_ = {};
  game_->mixer().SetFrozen(!real_time);
  return OkStatus();
}

void PlayMode::Update(std::chrono::nanoseconds real_delta) {
  if (!game_ || !is_real_time_) return;
  const auto begin = std::chrono::steady_clock::now();
  const Status status = game_->Tick(real_delta);
  if (status.ok()) {
    AddFrame(std::chrono::steady_clock::now() - begin, current_times_);
    measured_ += real_delta;
    if (measured_ >= std::chrono::milliseconds(500)) {
      last_times_ = std::exchange(current_times_, {});
      measured_ = {};
    }
  }
  if (!status.ok()) options_.logger->Error("play", status.ToString());
  if (!status.ok() || game_->has_quit()) {
    is_real_time_ = false;
    game_->mixer().SetFrozen(true);
  }
}

void PlayMode::AddFrame(std::chrono::nanoseconds time, StepTimes& times) const {
  ++times.frames;
  times.total += time;
  times.longest = std::max<decltype(times.longest)>(times.longest, time);
  const std::vector<SystemTime>& systems = game_->engine().system_times();
  // The systems of a game stay the same.
  if (times.systems.empty()) {
    times.systems = systems;
    return;
  }
  for (size_t i = 0; i < systems.size(); ++i) {
    times.systems[i].time += systems[i].time;
  }
}

StatusOr<PlayMode::StepTimes> PlayMode::Step(
    int frames, std::chrono::milliseconds time_limit) {
  MO_CHECK(game_, "there is no game");
  using Clock = std::chrono::steady_clock;
  const Clock::time_point begin = Clock::now();
  last_times_ = {};
  while (last_times_.frames < frames && !game_->has_quit()) {
    const Clock::time_point frame_begin = Clock::now();
    if (frame_begin - begin > time_limit) break;
    MO_RETURN_IF_ERROR(game_->Step(1));
    AddFrame(Clock::now() - frame_begin, last_times_);
  }
  return last_times_;
}

RenderScene PlayMode::GamePicture() const {
  MO_CHECK(game_, "there is no game");
  // There is none before the first frame.
  return last_drawn_ ? *last_drawn_
                     : ExtractRenderScene(game_->engine().scene());
}

StatusOr<Renderer*> PlayMode::GetRenderer() {
  if (options_.renderer) return options_.renderer;
  if (!own_renderer_) {
    if (!options_.create_renderer) {
      return Status(StatusCode::kUnavailable, "this editor cannot draw");
    }
    MO_ASSIGN_OR_RETURN(own_renderer_,
                        options_.create_renderer(
                            {.logger = options_.logger,
                             .load_asset =
                                 [this](const AssetId& id) {
                                   return options_.project->assets().Load(id);
                                 },
                             .jobs = options_.jobs}));
  }
  return own_renderer_.get();
}

StatusOr<RenderedImage> PlayMode::Draw(const RenderScene& scene, uint32_t width,
                                       uint32_t height) {
  MO_ASSIGN_OR_RETURN(Renderer* const renderer, GetRenderer());
  return renderer->RenderImage(scene, width, height);
}

Status PlayMode::RefreshAssets() {
  MO_ASSIGN_OR_RETURN(const RefreshReport report,
                      options_.project->RefreshAssets());
  if (report.changed.empty()) return OkStatus();
  UpdateAssetList();
  Renderer* const renderer =
      options_.renderer ? options_.renderer : own_renderer_.get();
  if (renderer) renderer->ReloadAssets(report.changed);
  for (const AssetId& id : report.changed) {
    if (!game_ || !options_.project->assets().Find(id)) continue;
    const Status status =
        game_->ReloadAsset({.id = id, .path = assets_.PathOf(id)});
    // Such as a mistake in a script. The game goes on with the old version.
    if (!status.ok()) options_.logger->Error("assets", status.message());
  }
  return OkStatus();
}

}  // namespace moengine
