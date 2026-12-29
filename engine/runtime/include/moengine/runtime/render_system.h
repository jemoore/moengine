// Draws the scene as part of the main loop.

#ifndef MOENGINE_RUNTIME_RENDER_SYSTEM_H_
#define MOENGINE_RUNTIME_RENDER_SYSTEM_H_

#include <functional>
#include <span>
#include <string_view>

#include "moengine/core/status.h"
#include "moengine/physics/physics_world.h"
#include "moengine/renderer/render_scene.h"
#include "moengine/runtime/engine.h"
#include "moengine/runtime/physics_system.h"
#include "moengine/runtime/ui_system.h"
#include "moengine/scene/scene.h"

namespace moengine {

// Where to draw bodies so that they seem to move steadily although physics
// moves them in steps. `interpolation` is as for System::Present.
//
// The offsets are relative to where the entities are now. If the game has
// changed them since the step, for example turned them, that shows at once.
DrawOffsets InterpolateMotions(const Scene& scene,
                               std::span<const BodyMotion> motions,
                               float interpolation);

class RenderSystem : public System {
 public:
  // Usually Renderer::Render. An error ends the game.
  using Draw = std::function<Status(const RenderScene&)>;

  // `physics` and `ui` must outlive this, and may be null. Add them to the
  // engine first.
  RenderSystem(Draw draw, const PhysicsSystem* physics, UiSystem* ui);

  std::string_view name() const override { return "renderer"; }
  Status Present(const Scene& scene, float interpolation) override;

 private:
  const Draw draw_;
  const PhysicsSystem* const physics_;
  UiSystem* const ui_;
};

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_RENDER_SYSTEM_H_
