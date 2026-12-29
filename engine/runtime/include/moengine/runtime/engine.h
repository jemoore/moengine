// The main loop: advances a scene in fixed steps and frames.

#ifndef MOENGINE_RUNTIME_ENGINE_H_
#define MOENGINE_RUNTIME_ENGINE_H_

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/runtime/fixed_clock.h"
#include "moengine/scene/component_registry.h"
#include "moengine/scene/scene.h"

namespace moengine {

// A part of the engine that takes part in the main loop, such as physics.
//
// Return an error only for what makes it impossible to continue, such as a lost
// GPU. It ends the current Tick or Step. Entities may be created at any time,
// but must be destroyed with Scene::QueueDestroy.
class System {
 public:
  virtual ~System() = default;

  // For messages, such as "physics".
  virtual std::string_view name() const = 0;

  // Called when the system is added to an engine, and whenever another scene
  // replaces the current one, which still exists during this call. The scene
  // exists until the next call, or until the system is destroyed.
  virtual void SceneChanged(Scene& /*scene*/) {}

  // Called for each step of kFixedDelta seconds.
  virtual Status FixedUpdate(Scene& /*scene*/) { return OkStatus(); }

  // Called once per frame, after its fixed steps, with the seconds since the
  // last frame.
  virtual Status Update(Scene& /*scene*/, float /*delta*/) {
    return OkStatus();
  }

  // Called last in a frame, to draw it. `interpolation` says what to draw: from
  // 0, how things were before the last fixed step, to 1, how they are now. This
  // is always a little late, but moves smoothly at any frame rate.
  virtual Status Present(const Scene& /*scene*/, float /*interpolation*/) {
    return OkStatus();
  }
};

// Several engines can exist at the same time. Not thread-safe.
class Engine {
 public:
  // Starts with an empty scene. Both arguments must outlive the engine.
  Engine(const ComponentRegistry& components, Logger& logger);
  Engine(const Engine&) = delete;
  Engine& operator=(const Engine&) = delete;

  // Systems run in the order in which they were added.
  void AddSystem(std::unique_ptr<System> system);

  Scene& scene() { return *scene_; }
  // Not allowed while a system runs.
  void SetScene(std::unique_ptr<Scene> scene);

  // Advances by the time that has really passed, and draws a frame. Runs from
  // zero to kMaxStepsPerTick fixed steps.
  Status Tick(Duration real_delta);

  // Runs `count` frames of exactly one fixed step each, as fast as possible and
  // regardless of the real time. Each draws how things are after its step. The
  // same start and the same calls give the
  // same result, which tests and agents rely on.
  Status Step(int count);

  // Since the engine was created.
  uint64_t fixed_steps() const { return fixed_steps_; }
  uint64_t frames() const { return frames_; }

 private:
  Status RunFrame(int fixed_steps, float delta, float interpolation);

  // Calls `function` for each system, and then destroys what they queued.
  template <typename Function>
  Status RunSystems(Function&& function);

  void ReportDropped(Duration dropped);

  const ComponentRegistry& components_;
  Logger& logger_;
  std::unique_ptr<Scene> scene_;
  std::vector<std::unique_ptr<System>> systems_;
  FixedClock clock_;
  uint64_t fixed_steps_ = 0;
  uint64_t frames_ = 0;
  bool running_ = false;

  Duration dropped_{};  // Not yet reported.
  uint64_t next_report_frame_ = 0;
};

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_ENGINE_H_
