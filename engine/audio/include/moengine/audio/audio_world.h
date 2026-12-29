// Plays the AudioSource components of a scene.

#ifndef MOENGINE_AUDIO_AUDIO_WORLD_H_
#define MOENGINE_AUDIO_AUDIO_WORLD_H_

#include <map>
#include <optional>

#include "moengine/audio/audio_mixer.h"
#include "moengine/audio/components.h"
#include "moengine/core/math.h"
#include "moengine/reflect/references.h"
#include "moengine/scene/entity.h"
#include "moengine/scene/scene.h"

namespace moengine {

// Not thread-safe.
class AudioWorld {
 public:
  // Both must outlive this.
  AudioWorld(const Scene& scene, AudioMixer& mixer);
  // Stops the sounds of the scene.
  ~AudioWorld();
  AudioWorld(const AudioWorld&) = delete;
  AudioWorld& operator=(const AudioWorld&) = delete;

  // Starts new sources with `play_on_start`, stops those that are gone, and
  // applies changes to components and places. Call it once per frame, before
  // AudioMixer::Update. `camera` is where the player hears from if there is no
  // AudioListener.
  void Update(const std::optional<Mat4>& camera);

  // For the AudioSource of an entity. Without one, these have no effect.
  //
  // Continues if it was paused, and otherwise starts from the beginning.
  void Play(Entity entity);
  void Pause(Entity entity);
  void Stop(Entity entity);
  bool IsPlaying(Entity entity) const;

 private:
  struct Source {
    AssetRef clip;
    VoiceId voice = 0;
  };

  VoiceSettings SettingsOf(Entity entity, const AudioSource& source) const;
  void Start(Entity entity, const AudioSource& component, Source& source);

  const Scene& scene_;
  AudioMixer& mixer_;
  std::map<Entity, Source> sources_;
};

}  // namespace moengine

#endif  // MOENGINE_AUDIO_AUDIO_WORLD_H_
