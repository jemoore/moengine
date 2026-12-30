// Plays the sounds of the scene as part of the main loop.

#ifndef MOENGINE_RUNTIME_AUDIO_SYSTEM_H_
#define MOENGINE_RUNTIME_AUDIO_SYSTEM_H_

#include <memory>
#include <string_view>

#include "moengine/audio/audio_mixer.h"
#include "moengine/audio/audio_world.h"
#include "moengine/core/status.h"
#include "moengine/runtime/engine.h"
#include "moengine/scene/scene.h"

namespace moengine {

// Add it to the engine after everything that moves entities or starts sounds.
class AudioSystem : public System {
 public:
  // `mixer` must outlive this.
  explicit AudioSystem(AudioMixer& mixer) : mixer_(mixer) {}

  std::string_view name() const override { return "audio"; }
  // Stops the sounds of components. Others play on, such as music.
  void SceneChanged(Scene& scene) override;
  Status Update(Scene& scene, const FrameTime& time) override;

  // That of the current scene. Only after the system was added to an engine.
  // Another scene has another world.
  AudioWorld& world();

 private:
  AudioMixer& mixer_;
  std::unique_ptr<AudioWorld> world_;
};

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_AUDIO_SYSTEM_H_
