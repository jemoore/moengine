// Plays a project in a window, with sound, and uses changed files at once. For
// trying things out by hand until there are an editor and a player.
//
//   moengine_play tests/projects/feature_showcase
//
// With --frames N, stops after N frames, and fails if anything went wrong.

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "graphics_device.h"
#include "moengine/core/file_system.h"
#include "moengine/core/job_system.h"
#include "moengine/core/log.h"
#include "moengine/editor/asset_pipeline.h"
#include "moengine/editor/asset_watcher.h"
#include "moengine/editor/engine_importers.h"
#include "moengine/platform/window.h"
#include "moengine/renderer/renderer.h"
#include "moengine/runtime/game.h"
#include "test_gpu.h"

namespace moengine {
namespace {

void Report(Logger& logger, const RefreshReport& report) {
  for (const AssetProblem& problem : report.problems) {
    logger.Log(problem.is_error ? LogLevel::kError : LogLevel::kWarning,
               "assets", problem.message, {{"file", problem.path}});
  }
}

std::vector<AssetRef> AssetsOf(const AssetPipeline& pipeline) {
  std::vector<AssetRef> assets;
  for (const AssetInfo* const asset : pipeline.List()) {
    assets.push_back({.id = asset->id, .path = asset->path});
  }
  return assets;
}

Status Play(const std::filesystem::path& directory, int frame_limit) {
  Logger logger;
  logger.AddSink(std::make_shared<ConsoleLogSink>());
  MO_ASSIGN_OR_RETURN(const FileSystem files, FileSystem::Open(directory));
  MO_ASSIGN_OR_RETURN(const std::string settings_text,
                      files.ReadFile("project.json"));
  MO_ASSIGN_OR_RETURN(const ProjectSettings settings,
                      ReadProjectSettings(settings_text));
  ComponentRegistry components;
  RegisterEngineComponents(components);

  AssetPipeline pipeline(files);
  AddEngineImporters(pipeline, components);
  MO_ASSIGN_OR_RETURN(const RefreshReport first, pipeline.Refresh());
  Report(logger, first);

  MO_ASSIGN_OR_RETURN(void* const vulkan,
                      GraphicsDevice::LoadVulkan(TestVulkanLibrary()));
  MO_ASSIGN_OR_RETURN(
      const std::unique_ptr<Window> window,
      Window::Create(
          {.title = settings.name, .vulkan_get_instance_proc_addr = vulkan}));
  const auto load = [&](const AssetId& id) { return pipeline.Load(id); };
  JobSystem jobs(4);
  JobSystem import_jobs(1);
  MO_ASSIGN_OR_RETURN(const std::unique_ptr<Renderer> renderer,
                      CreateTestRenderer({.logger = &logger,
                                          .load_asset = load,
                                          .jobs = &jobs,
                                          .window = window.get()}));
  AssetStore assets(logger, &jobs, load);
  assets.SetAssets(AssetsOf(pipeline));
  Game game(
      {.components = &components,
       .logger = &logger,
       .assets = &assets,
       .jobs = &jobs,
       .read_scene =
           [&](std::string_view path) { return files.ReadFile(path); },
       .settings = settings,
       .window =
           {.size =
                [&] {
                  const WindowSize size = window->FramebufferSize();
                  return Vec2(size.width, size.height);
                },
            .set_cursor_locked =
                [&](bool locked) { window->SetCursorLocked(locked); },
            .set_title =
                [&](const std::string& title) { window->SetTitle(title); },
            .set_fullscreen = [&](bool on) { window->SetFullscreen(on); }},
       .draw =
           [&](const RenderScene& scene) { return renderer->Render(scene); },
       .open_audio_device = true});
  MO_RETURN_IF_ERROR(game.LoadScene(settings.start_scene));

  AssetWatcher watcher(files, pipeline, import_jobs);
  auto last = std::chrono::steady_clock::now();
  for (int frame = 0; !window->ShouldClose() && !game.has_quit() &&
                      (frame_limit == 0 || frame < frame_limit);
       ++frame) {
    Window::PollEvents();
    for (const InputEvent& event : window->TakeInput()) {
      MO_RETURN_IF_ERROR(game.input().Handle(event));
    }
    const auto now = std::chrono::steady_clock::now();
    if (const auto report = watcher.Update(now)) {
      MO_RETURN_IF_ERROR(report->status());
      Report(logger, **report);
      assets.SetAssets(AssetsOf(pipeline));
      renderer->ReloadAssets((*report)->changed);
      for (const AssetId& id : (*report)->changed) {
        if (!pipeline.Find(id)) continue;  // It was deleted.
        const Status status =
            game.ReloadAsset({.id = id, .path = assets.PathOf(id)});
        if (!status.ok()) logger.Error("assets", status.message());
      }
    }
    MO_RETURN_IF_ERROR(game.Tick(now - last));
    last = now;
  }
  if (frame_limit > 0 && renderer->problem_count() > 0) {
    return Status(StatusCode::kInternal, "the renderer had problems");
  }
  return OkStatus();
}

}  // namespace
}  // namespace moengine

// An exception would end the program, which is right for a test.
// NOLINTNEXTLINE(bugprone-exception-escape,misc-const-correctness)
int main(int argc, char** argv) {
  int frame_limit = 0;
  if (argc == 4 && std::string_view(argv[2]) == "--frames") {
    frame_limit = static_cast<int>(std::strtol(argv[3], nullptr, 10));
  }
  if (argc != 2 && frame_limit <= 0) {
    std::cerr << "Usage: " << argv[0] << " <project> [--frames N]\n";
    return 2;
  }
  const moengine::Status status = moengine::Play(argv[1], frame_limit);
  if (!status.ok()) {
    std::cerr << status << "\n";
    return 1;
  }
  return 0;
}
