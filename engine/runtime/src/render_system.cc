#include "moengine/runtime/render_system.h"

#include <utility>

#include "moengine/core/check.h"
#include "moengine/core/math.h"

namespace moengine {

DrawOffsets InterpolateMotions(const Scene& scene,
                               std::span<const BodyMotion> motions,
                               float interpolation) {
  DrawOffsets offsets;
  if (interpolation >= 1) return offsets;
  for (const auto& [entity, from, to] : motions) {
    if (!scene.IsAlive(entity)) continue;
    const Vec3 moved = (from.position - to.position) * (1 - interpolation);
    const Quat turned = glm::slerp(from.rotation, to.rotation, interpolation) *
                        glm::conjugate(to.rotation);
    // Turns around where the entity is now, which need not be `to`.
    const Vec3 center(scene.WorldMatrix(entity)[3]);
    offsets.emplace(entity,
                    ComposeTrs({.position = center + moved - turned * center,
                                .rotation = turned}));
  }
  return offsets;
}

RenderSystem::RenderSystem(Draw draw, const PhysicsSystem* physics,
                           UiSystem* ui)
    : draw_(std::move(draw)), physics_(physics), ui_(ui) {
  MO_CHECK(draw_, "there is nothing to draw with");
}

Status RenderSystem::Present(const Scene& scene, float interpolation) {
  DrawOffsets offsets;
  if (physics_) {
    offsets =
        InterpolateMotions(scene, physics_->world().motions(), interpolation);
  }
  RenderScene drawn = ExtractRenderScene(scene, offsets);
  if (ui_) drawn.overlay = ui_->Draw(scene);
  return draw_(drawn);
}

}  // namespace moengine
