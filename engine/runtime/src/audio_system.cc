#include "moengine/runtime/audio_system.h"

#include <cstddef>
#include <optional>

#include "moengine/core/check.h"
#include "moengine/core/math.h"
#include "moengine/renderer/components.h"

namespace moengine {
namespace {

// Where the camera is that the renderer uses.
std::optional<Mat4> PlaceOfCamera(const Scene& scene) {
  Entity best = kNullEntity;
  size_t count = 0;
  scene.ForEach<Camera>([&](Entity entity, const Camera&) {
    best = entity;
    ++count;
  });
  if (count == 0) return std::nullopt;
  if (count > 1) {
    const Camera* highest = nullptr;
    for (const Entity entity : scene.InOrder()) {
      const auto* const camera = scene.TryGet<Camera>(entity);
      if (camera && (!highest || camera->priority > highest->priority)) {
        highest = camera;
        best = entity;
      }
    }
  }
  return scene.WorldMatrix(best);
}

}  // namespace

void AudioSystem::SceneChanged(Scene& scene) {
  world_ = std::make_unique<AudioWorld>(scene, mixer_);
}

Status AudioSystem::Update(Scene& scene, const FrameTime& time) {
  world().Update(PlaceOfCamera(scene));
  mixer_.Update(time.real_delta);
  return OkStatus();
}

AudioWorld& AudioSystem::world() {
  MO_CHECK(world_, "the system was not added to an engine");
  return *world_;
}

}  // namespace moengine
