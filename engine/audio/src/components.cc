#include "moengine/audio/components.h"

namespace moengine {

void RegisterAudioComponents(ComponentRegistry& components) {
  components.types()
      .Enum<AudioBus>("AudioBus")
      .Value("master", AudioBus::kMaster)
      .Value("music", AudioBus::kMusic)
      .Value("sfx", AudioBus::kSfx);
  components.Component<AudioSource>("AudioSource")
      .Doc("Plays a sound.")
      .Field("clip", &AudioSource::clip)
      .Asset("Audio")
      .Field("volume", &AudioSource::volume)
      .Range(0, 10)
      .Field("pitch", &AudioSource::pitch)
      .Doc("2 is twice as fast and an octave higher.")
      .Range(0.1, 10)
      .Field("loop", &AudioSource::loop)
      .Field("play_on_start", &AudioSource::play_on_start)
      .Field("spatial", &AudioSource::spatial)
      .Doc("Whether it is heard from where the entity is.")
      .Field("min_distance", &AudioSource::min_distance)
      .Doc("Closer than this, it is not louder.")
      .Range(0, 10'000)
      .Unit("m")
      .Field("max_distance", &AudioSource::max_distance)
      .Doc("From here on, it is silent.")
      .Range(0, 10'000)
      .Unit("m")
      .Field("bus", &AudioSource::bus);
  components.Component<AudioListener>("AudioListener")
      .Doc("Where the player hears from. Otherwise, that is the camera.");
}

}  // namespace moengine
