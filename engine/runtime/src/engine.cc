#include "moengine/runtime/engine.h"

#include <algorithm>
#include <chrono>
#include <string>
#include <utility>

#include "moengine/core/check.h"

namespace moengine {

Engine::Engine(const ComponentRegistry& components, Logger& logger)
    : components_(components),
      logger_(logger),
      scene_(std::make_unique<Scene>(components)) {}

void Engine::AddSystem(std::unique_ptr<System> system) {
  MO_CHECK(system, "there is no system");
  MO_CHECK(!running_, "not allowed while a system runs");
  system->SceneChanged(*scene_);
  systems_.push_back(std::move(system));
}

void Engine::SetScene(std::unique_ptr<Scene> scene) {
  MO_CHECK(scene, "there is no scene");
  MO_CHECK(&scene->components() == &components_, "different component types");
  MO_CHECK(!running_, "not allowed while a system runs");
  // The old one is destroyed when no system uses it any more.
  std::swap(scene_, scene);
  for (const std::unique_ptr<System>& system : systems_) {
    system->SceneChanged(*scene_);
  }
}

Status Engine::Tick(Duration real_delta) {
  const FixedClock::Advance advance = clock_.Add(real_delta);
  ReportDropped(advance.dropped);
  // Limited like the fixed steps, so that both see about the same time.
  constexpr float kMaxDelta = kMaxStepsPerTick * kFixedDelta;
  const float delta = std::clamp(
      std::chrono::duration<float>(real_delta).count(), 0.0f, kMaxDelta);
  return RunFrame(advance.steps, delta, advance.interpolation);
}

Status Engine::Step(int count) {
  for (int i = 0; i < count; ++i) {
    MO_RETURN_IF_ERROR(RunFrame(/*fixed_steps=*/1, kFixedDelta,
                                /*interpolation=*/1));
  }
  return OkStatus();
}

template <typename Function>
Status Engine::RunSystems(Function&& function) {
  Status status;
  running_ = true;
  for (const std::unique_ptr<System>& system : systems_) {
    status = function(*system);
    if (!status.ok()) {
      status = status.WithContext(system->name());
      break;
    }
  }
  running_ = false;
  scene_->ApplyQueuedDestroys();
  return status;
}

Status Engine::RunFrame(int fixed_steps, float delta, float interpolation) {
  MO_CHECK(!running_, "not allowed while a system runs");
  for (int i = 0; i < fixed_steps; ++i) {
    MO_RETURN_IF_ERROR(RunSystems(
        [&](System& system) { return system.FixedUpdate(*scene_); }));
    ++fixed_steps_;
  }
  MO_RETURN_IF_ERROR(RunSystems(
      [&](System& system) { return system.Update(*scene_, delta); }));
  MO_RETURN_IF_ERROR(RunSystems(
      [&](System& system) { return system.Present(*scene_, interpolation); }));
  ++frames_;
  return OkStatus();
}

void Engine::ReportDropped(Duration dropped) {
  dropped_ += dropped;
  if (dropped_ == Duration(0) || frames_ < next_report_frame_) return;
  // A slow game drops time in every frame, so do not report each one.
  constexpr uint64_t kFramesBetweenReports = 60;
  next_report_frame_ = frames_ + kFramesBetweenReports;
  const auto lost =
      std::chrono::duration_cast<std::chrono::milliseconds>(dropped_);
  logger_.Warning("engine", "too slow; the game lost time",
                  {{"milliseconds", std::to_string(lost.count())}});
  dropped_ = Duration(0);
}

}  // namespace moengine
