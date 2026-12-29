// Components that make sound.

#ifndef MOENGINE_AUDIO_COMPONENTS_H_
#define MOENGINE_AUDIO_COMPONENTS_H_

#include <cstdint>

#include "moengine/reflect/references.h"
#include "moengine/scene/component_registry.h"

namespace moengine {

// Groups of sounds with a common volume.
enum class AudioBus : uint8_t { kMaster, kMusic, kSfx };

struct AudioSource {
  AssetRef clip;
  float volume = 1;
  float pitch = 1;
  bool loop = false;
  bool play_on_start = true;
  // Whether it comes from the place of the entity. Its volume then falls evenly
  // from `min_distance` to `max_distance`, where it is silent.
  bool spatial = true;
  float min_distance = 1;
  float max_distance = 50;
  AudioBus bus = AudioBus::kSfx;
};

// Where the player hears from. A scene uses the first one in its hierarchy, or
// the camera if there is none.
struct AudioListener {};

void RegisterAudioComponents(ComponentRegistry& components);

}  // namespace moengine

#endif  // MOENGINE_AUDIO_COMPONENTS_H_
