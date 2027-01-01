#include "moengine/runtime/player.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string_view>
#include <thread>
#include <utility>

#include "moengine/core/check.h"
#include "moengine/core/file_system.h"
#include "moengine/core/job_system.h"
#include "moengine/platform/window.h"
#include "moengine/renderer/render_scene.h"
#include "moengine/renderer/renderer.h"
#include "moengine/runtime/asset_store.h"
#include "moengine/runtime/game.h"

namespace moengine {
namespace {

// Remembers the first error.
class ErrorSink : public LogSink {
 public:
  void Write(const LogEntry& entry) override {
    if (entry.level != LogLevel::kError) return;
    const std::scoped_lock lock(mutex_);
    if (status_.ok()) status_ = Status(StatusCode::kInternal, entry.message);
  }
  Status status() const {
    const std::scoped_lock lock(mutex_);
    return status_;
  }

 private:
  mutable std::mutex mutex_;
  Status status_;  // Guarded by mutex_.
};

// What a game needs besides a window.
class Parts {
 public:
  static StatusOr<std::unique_ptr<Parts>> Create(const PlayerOptions& options) {
    MO_CHECK(options.package && options.logger, "options are missing");
    std::unique_ptr<Parts> parts(new Parts(options));
    if (!options.user_directory.empty()) {
      MO_ASSIGN_OR_RETURN(parts->user_files_,
                          FileSystem::Open(options.user_directory));
    }
    return parts;
  }
  Parts(const Parts&) = delete;
  Parts& operator=(const Parts&) = delete;

  // Without window, drawing and sound.
  Game::Options GameOptions() {
    return {.components = &components_,
            .logger = options_.logger,
            .assets = &assets_,
            .jobs = &jobs_,
            .user_files = user_files_ ? &*user_files_ : nullptr,
            .read_scene =
                [this](std::string_view path) {
                  return options_.package->ReadScene(path);
                },
            .settings = options_.package->settings(),
            .window = {},
            .draw = {}};
  }
  StatusOr<std::unique_ptr<Renderer>> CreateRenderer(Window* window) {
    return Renderer::Create(
        {.logger = options_.logger,
         .load_asset = [this](const AssetId& id) { return assets_.Load(id); },
         .jobs = &jobs_,
         .window = window,
         .vulkan_library = options_.vulkan_library});
  }

 private:
  explicit Parts(const PlayerOptions& options)
      : options_(options),
        jobs_(JobSystem::DefaultWorkerCount()),
        assets_(*options.logger, &jobs_, [&options](const AssetId& id) {
          return options.package->ReadAsset(id);
        }) {
    RegisterEngineComponents(components_);
    assets_.SetAssets(options.package->assets());
  }

  const PlayerOptions& options_;
  ComponentRegistry components_;
  JobSystem jobs_;
  AssetStore assets_;
  std::optional<FileSystem> user_files_;
};

void ShowIcon(const GamePackage& package, Window& window, Logger& logger) {
  const StatusOr<Texture> icon = package.ReadIcon();
  if (!icon.ok()) {
    if (icon.status().code() != StatusCode::kNotFound) {
      logger.Warning("player", icon.status().message());
    }
    return;
  }
  constexpr uint32_t kSmallest = 16;
  std::vector<WindowIcon> sizes;
  for (uint32_t level = 0; level < icon->mips.size(); ++level) {
    const uint32_t size = MipSize(icon->width, level);
    if (size < kSmallest) break;
    sizes.push_back(
        {.size = static_cast<int>(size), .pixels = icon->mips[level]});
  }
  window.SetIcon(sizes);
}

}  // namespace

Status PlayGame(const PlayerOptions& options) {
  MO_ASSIGN_OR_RETURN(const std::unique_ptr<Parts> parts,
                      Parts::Create(options));
  MO_ASSIGN_OR_RETURN(void* const vulkan,
                      Renderer::LoadVulkan(options.vulkan_library));
  const ProjectSettings& settings = options.package->settings();
  MO_ASSIGN_OR_RETURN(
      const std::unique_ptr<Window> window,
      Window::Create({.title = settings.name,
                      .size = settings.window.size,
                      .vulkan_get_instance_proc_addr = vulkan}));
  ShowIcon(*options.package, *window, *options.logger);
  if (settings.window.fullscreen) window->SetFullscreen(true);
  MO_ASSIGN_OR_RETURN(const std::unique_ptr<Renderer> renderer,
                      parts->CreateRenderer(window.get()));

  Game::Options game_options = parts->GameOptions();
  game_options.window = {
      .size =
          [&] {
            const WindowSize size = window->FramebufferSize();
            return Vec2(size.width, size.height);
          },
      .set_cursor_locked =
          [&](bool locked) { window->SetCursorLocked(locked); },
      .set_title = [&](const std::string& title) { window->SetTitle(title); },
      .set_fullscreen = [&](bool on) { window->SetFullscreen(on); }};
  bool is_first = true;
  game_options.draw = [&](const RenderScene& scene) -> Status {
    // So that the game does not begin with an empty world that fills up.
    if (std::exchange(is_first, false)) {
      MO_RETURN_IF_ERROR(renderer->Preload(scene));
    }
    return renderer->Render(scene);
  };
  game_options.open_audio_device = true;
  game_options.seed =
      (uint64_t{std::random_device()()} << 32) | std::random_device()();
  Game game(std::move(game_options));
  MO_RETURN_IF_ERROR(game.LoadScene(settings.start_scene));

  using Clock = std::chrono::steady_clock;
  Clock::time_point last = Clock::now();
  for (int frame = 0; !window->ShouldClose() && !game.has_quit() &&
                      (options.frame_limit == 0 || frame < options.frame_limit);
       ++frame) {
    Window::PollEvents();
    for (const InputEvent& event : window->TakeInput()) {
      MO_RETURN_IF_ERROR(game.input().Handle(event));
    }
    const Clock::time_point now = Clock::now();
    MO_RETURN_IF_ERROR(game.Tick(now - last));
    // Loading the first scene is not time in the game.
    last = frame == 0 ? Clock::now() : now;
    if (window->IsMinimized()) {
      // Drawing waits for the display, but there is nothing to draw.
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  }
  if (options.frame_limit > 0 && renderer->problem_count() > 0) {
    return Status(StatusCode::kInternal, "the graphics driver has complained");
  }
  return OkStatus();
}

Status TestGame(const PlayerOptions& options) {
  constexpr uint32_t kWidth = 640;
  constexpr uint32_t kHeight = 360;
  const auto errors = std::make_shared<ErrorSink>();
  options.logger->AddSink(errors);
  MO_ASSIGN_OR_RETURN(const std::unique_ptr<Parts> parts,
                      Parts::Create(options));
  Game::Options game_options = parts->GameOptions();
  game_options.window.size = [] { return Vec2(kWidth, kHeight); };
  std::optional<RenderScene> picture;
  game_options.draw = [&](const RenderScene& scene) {
    picture = scene;
    return OkStatus();
  };
  Game game(std::move(game_options));
  MO_RETURN_IF_ERROR(game.LoadScene(options.package->settings().start_scene));
  MO_RETURN_IF_ERROR(game.Step(options.frame_limit));
  if (picture && picture->camera) {
    const StatusOr<std::unique_ptr<Renderer>> renderer =
        parts->CreateRenderer(/*window=*/nullptr);
    if (renderer.ok()) {
      MO_RETURN_IF_ERROR(
          (*renderer)->RenderImage(*picture, kWidth, kHeight).status());
    } else {
      options.logger->Warning(
          "player", "no picture was tested: " + renderer.status().message());
    }
  }
  return errors->status();
}

}  // namespace moengine
