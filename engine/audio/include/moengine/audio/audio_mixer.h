// Plays sounds.

#ifndef MOENGINE_AUDIO_AUDIO_MIXER_H_
#define MOENGINE_AUDIO_AUDIO_MIXER_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>

#include "moengine/audio/components.h"
#include "moengine/core/job_system.h"
#include "moengine/core/log.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/reflect/references.h"

namespace moengine {

// Values that make no sense are replaced by the closest that do.
struct VoiceSettings {
  float volume = 1;
  float pitch = 1;
  bool loop = false;
  AudioBus bus = AudioBus::kSfx;
  std::optional<Vec3> position;  // Without one, it is heard evenly.
  float min_distance = 1;
  float max_distance = 50;

  friend bool operator==(const VoiceSettings&, const VoiceSettings&) = default;
};

// A sound that was started. Never used twice. 0 is none.
using VoiceId = uint64_t;

// Which sounds play is decided by the time given to Update, and not by the
// sound card. So it is the same in each run, and without a sound card.
//
// Not thread-safe, except for Render.
class AudioMixer {
 public:
  using AssetLoader = std::function<StatusOr<std::string>(const AssetId&)>;

  struct Options {
    Logger* logger = nullptr;  // Required.
    // Must outlive the mixer. Null to do all work on the calling thread.
    JobSystem* jobs = nullptr;
    AssetLoader load_asset;  // Required.
    // Whether to use the sound card. Without one, or until there is one, all is
    // the same but silent.
    bool open_device = true;
    int max_voices = 64;
  };

  explicit AudioMixer(Options options);
  ~AudioMixer();
  AudioMixer(const AudioMixer&) = delete;
  AudioMixer& operator=(const AudioMixer&) = delete;

  // Starts a sound. If there are too many, stops the quietest one, which can be
  // the new one. Returns 0 if that is so, or if the sound cannot be loaded,
  // which is logged once.
  VoiceId Play(const AssetRef& clip, const VoiceSettings& settings);

  // These have no effect on a voice that has ended.
  void Stop(VoiceId voice);
  void SetPaused(VoiceId voice, bool paused);
  void Change(VoiceId voice, const VoiceSettings& settings);
  void StopAll();
  // Stops time for everything that is heard, such as while the whole game is
  // paused by a tool. Changes nothing else, so IsPaused does not tell.
  void SetFrozen(bool frozen);

  // Whether it has not ended yet. True while it is paused.
  bool IsActive(VoiceId voice) const;
  bool IsPaused(VoiceId voice) const;
  int active_voices() const;

  // From 0 to 10. The volume of kMaster applies to everything.
  void SetBusVolume(AudioBus bus, float volume);
  float bus_volume(AudioBus bus) const;

  // Where the player is. The view is along -Z of `world`, and up is +Y.
  void SetListener(const Mat4& world);

  // Call once per frame.
  void Update(float delta);

  // Reads a clip again the next time it is played, after its file has changed.
  void ForgetClip(const AssetId& clip);

  // Mixes the next samples, left and right in turns, at 48 kHz. Only without a
  // device, which does this otherwise. For tests and for recording.
  void Render(std::span<float> samples);

 private:
  class Impl;
  const std::unique_ptr<Impl> impl_;
};

}  // namespace moengine

#endif  // MOENGINE_AUDIO_AUDIO_MIXER_H_
