#include "moengine/runtime/engine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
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

void Engine::SetTimeScale(double scale) {
  if (!std::isnan(scale)) time_scale_ = std::clamp(scale, 0.0, kMaxTimeScale);
}

Status Engine::Tick(Duration real_delta) {
  const FixedClock::Advance advance = clock_.Add(real_delta, time_scale_);
  ReportDropped(advance.dropped);
  // Limited like the fixed steps, so that both see about the same time.
  constexpr float kMaxDelta = kMaxStepsPerTick * kFixedDelta;
  const float delta = std::clamp(
      std::chrono::duration<float>(real_delta).count(), 0.0f, kMaxDelta);
  return RunFrame(advance, delta, advance.interpolation);
}

Status Engine::Step(int count) {
  for (int i = 0; i < count; ++i) {
    MO_RETURN_IF_ERROR(RunFrame(clock_.AddStep(time_scale_), kFixedDelta,
                                /*interpolation=*/1));
  }
  return OkStatus();
}

template <typename Function>
Status Engine::RunSystems(Function&& function) {
  Status status;
  running_ = true;
  for (size_t i = 0; i < systems_.size(); ++i) {
    const std::unique_ptr<System>& system = systems_[i];
    const auto begin = std::chrono::steady_clock::now();
    status = function(*system);
    current_times_[i] += std::chrono::steady_clock::now() - begin;
    if (!status.ok()) {
      status = status.WithContext(system->name());
      break;
    }
  }
  running_ = false;
  scene_->ApplyQueuedDestroys();
  return status;
}

Status Engine::Redraw() {
  MO_CHECK(!running_, "not allowed while a system runs");
  if (frames_ == 0) return OkStatus();
  return RunSystems(
      [&](System& system) { return system.Present(*scene_, interpolation_); });
}

Status Engine::RunFrame(const FixedClock::Advance& advance, float real_delta,
                        float interpolation) {
  MO_CHECK(!running_, "not allowed while a system runs");
  interpolation_ = interpolation;
  current_times_.assign(systems_.size(), {});
  const FrameTime frame{.delta = real_delta * static_cast<float>(time_scale_),
                        .real_delta = real_delta};
  const auto seconds = [this](double steps) {
    return (static_cast<double>(fixed_steps_) + steps) / kFixedStepsPerSecond;
  };
  for (int i = 0; i < advance.steps; ++i) {
    time_ = {.now = seconds(1), .delta = kFixedDelta, .frame = frames_};
    MO_RETURN_IF_ERROR(RunSystems(
        [&](System& system) { return system.FixedUpdate(*scene_); }));
    ++fixed_steps_;
  }
  time_ = {.now = seconds(static_cast<double>(advance.interpolation)),
           .delta = frame.delta,
           .frame = frames_};
  MO_RETURN_IF_ERROR(RunSystems(
      [&](System& system) { return system.Update(*scene_, frame); }));
  MO_RETURN_IF_ERROR(RunSystems(
      [&](System& system) { return system.Present(*scene_, interpolation); }));
  ++frames_;
  system_times_.resize(systems_.size());
  for (size_t i = 0; i < systems_.size(); ++i) {
    system_times_[i].name = systems_[i]->name();
    system_times_[i].time = current_times_[i];
  }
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
