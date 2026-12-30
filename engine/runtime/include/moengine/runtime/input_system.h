// Gives each fixed step and frame its input.

#ifndef MOENGINE_RUNTIME_INPUT_SYSTEM_H_
#define MOENGINE_RUNTIME_INPUT_SYSTEM_H_

#include <string_view>

#include "moengine/core/status.h"
#include "moengine/platform/input.h"
#include "moengine/runtime/engine.h"
#include "moengine/scene/scene.h"

namespace moengine {

// Add it to the engine before everything that uses `input`. Pass events to
// Input::Handle between ticks.
class InputSystem : public System {
 public:
  // `input` must outlive this.
  explicit InputSystem(Input& input) : input_(input) {}

  std::string_view name() const override { return "input"; }
  Status FixedUpdate(Scene& /*scene*/) override {
    input_.BeginFixedStep();
    return OkStatus();
  }
  Status Update(Scene& /*scene*/, const FrameTime& /*time*/) override {
    input_.BeginFrame();
    return OkStatus();
  }

 private:
  Input& input_;
};

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_INPUT_SYSTEM_H_
