#include "moengine/audio/audio_mixer.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "audio_clip.h"
#include "audio_device.h"
#include "miniaudio.h"
#include "moengine/assets/original_file.h"
#include "moengine/core/check.h"

namespace moengine {
namespace {

// 10 ms. Sudden changes of the volume are heard as clicks.
constexpr ma_uint32 kFadeFrames = kSampleRate / 100;
// How long to keep a voice that was stopped, so that it can fade out.
constexpr double kStopSeconds = 0.1;
// How long to keep one that has ended. The sound card can be behind.
constexpr double kEndSeconds = 1;
// After there was no device, and after one was lost.
constexpr double kRetrySeconds = 5;
constexpr double kReopenSeconds = 0.5;

constexpr float kMaxVolume = 10;
constexpr float kMinPitch = 0.1f;
constexpr float kMaxPitch = 10;

float Limit(float value, float low, float high, float fallback) {
  return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
}

VoiceSettings Sanitize(VoiceSettings settings) {
  settings.volume = Limit(settings.volume, 0, kMaxVolume, 0);
  settings.pitch = Limit(settings.pitch, kMinPitch, kMaxPitch, 1);
  settings.min_distance = Limit(settings.min_distance, 0, 1e6f, 1);
  settings.max_distance = Limit(settings.max_distance, 0, 1e6f, 50);
  // Without a range, miniaudio would play at full volume everywhere.
  settings.max_distance =
      std::max(settings.max_distance, settings.min_distance + 0.001f);
  if (settings.position && !(std::isfinite(settings.position->x) &&
                             std::isfinite(settings.position->y) &&
                             std::isfinite(settings.position->z))) {
    settings.position = Vec3(0);
  }
  return settings;
}

// miniaudio's side of a voice.
class Sound {
 public:
  static StatusOr<std::unique_ptr<Sound>> Create(
      ma_engine& engine, ma_sound_group& group,
      std::shared_ptr<const AudioClip> clip, const VoiceSettings& settings) {
    std::unique_ptr<Sound> sound(new Sound(std::move(clip)));
    ma_data_source* source = nullptr;
    sound->samples_ = sound->clip_->samples();
    if (sound->samples_) {
      const uint32_t channels = sound->clip_->channels();
      if (ma_audio_buffer_ref_init(ma_format_f32, channels,
                                   sound->samples_->data(),
                                   sound->samples_->size() / channels,
                                   &sound->buffer_) != MA_SUCCESS) {
        return Failed();
      }
      source = &sound->buffer_;
    } else {
      MO_ASSIGN_OR_RETURN(sound->decoder_,
                          AudioDecoder::Open(sound->clip_->file()));
      source = &sound->decoder_->decoder();
    }
    ma_sound_config config = ma_sound_config_init_2(&engine);
    config.pDataSource = source;
    config.pInitialAttachment = &group;
    config.volumeSmoothTimeInPCMFrames = kFadeFrames;
    if (ma_sound_init_ex(&engine, &config, &sound->sound_) != MA_SUCCESS) {
      return Failed();
    }
    sound->initialized_ = true;
    sound->group_ = &group;
    // Fades to zero, while others stay loud however far away they are.
    ma_sound_set_attenuation_model(&sound->sound_, ma_attenuation_model_linear);
    ma_sound_set_doppler_factor(&sound->sound_, 0);
    sound->Change(settings);
    return sound;
  }

  ~Sound() {
    if (initialized_) ma_sound_uninit(&sound_);
    if (samples_) ma_audio_buffer_ref_uninit(&buffer_);
  }
  Sound(const Sound&) = delete;
  Sound& operator=(const Sound&) = delete;

  void Change(const VoiceSettings& settings) {
    ma_sound_set_volume(&sound_, settings.volume);
    ma_sound_set_pitch(&sound_, settings.pitch);
    ma_sound_set_looping(&sound_, settings.loop ? MA_TRUE : MA_FALSE);
    ma_sound_set_spatialization_enabled(&sound_,
                                        settings.position ? MA_TRUE : MA_FALSE);
    if (settings.position) {
      const Vec3& position = *settings.position;
      ma_sound_set_position(&sound_, position.x, position.y, position.z);
      ma_sound_set_min_distance(&sound_, settings.min_distance);
      ma_sound_set_max_distance(&sound_, settings.max_distance);
    }
  }
  // Has no effect if it is there already.
  void MoveTo(ma_sound_group& group) {
    if (group_ == &group) return;
    group_ = &group;
    ma_node_attach_output_bus(&sound_, 0, &group, 0);
  }
  void Start() { ma_sound_start(&sound_); }
  void FadeOut() {
    ma_sound_stop_with_fade_in_pcm_frames(&sound_, kFadeFrames);
  }
  void Resume() {
    ma_sound_reset_stop_time(&sound_);
    // From where it is, since it may not be silent yet.
    ma_sound_set_fade_in_pcm_frames(&sound_, -1, 1, kFadeFrames);
    ma_sound_start(&sound_);
  }
  bool at_end() const { return ma_sound_at_end(&sound_) == MA_TRUE; }

 private:
  explicit Sound(std::shared_ptr<const AudioClip> clip)
      : clip_(std::move(clip)) {}
  static Status Failed() {
    return Status(StatusCode::kInternal, "the sound cannot be created");
  }

  const std::shared_ptr<const AudioClip> clip_;
  // Where the samples come from: one of these two.
  std::shared_ptr<const AudioClip::Samples> samples_;
  ma_audio_buffer_ref buffer_ = {};
  std::unique_ptr<AudioDecoder> decoder_;

  ma_sound sound_ = {};
  bool initialized_ = false;
  const ma_sound_group* group_ = nullptr;
};

// Something to do on the thread that mixes. miniaudio does not protect all of
// its values against changes while it uses them.
struct Command {
  enum class Kind : uint8_t {
    kStart,
    kChange,
    kFadeOut,
    kResume,
    kBusVolume,
    kListener,
  };
  Kind kind = Kind::kStart;
  std::shared_ptr<Sound> sound = nullptr;
  VoiceSettings settings = {};  // For kChange.
  AudioBus bus = AudioBus::kMaster;
  float volume = 1;  // For kBusVolume.
  // For kListener.
  Vec3 position = Vec3(0);
  Vec3 forward = Vec3(0);
  Vec3 up = Vec3(0);
};

struct Voice {
  std::shared_ptr<const AudioClip> clip;
  VoiceSettings settings;
  double position = 0;  // In the clip, in seconds.
  bool paused = false;
  std::shared_ptr<Sound> sound;
};

// A voice that only still has to fall silent.
struct EndedSound {
  std::shared_ptr<Sound> sound;
  double seconds_left = 0;
};

// What a job that opens the device leaves behind.
struct Opening {
  std::mutex mutex;
  std::optional<StatusOr<std::unique_ptr<AudioDevice>>> result;
};

}  // namespace

class AudioMixer::Impl {
 public:
  explicit Impl(Options options) : options_(std::move(options)) {
    MO_CHECK(options_.logger, "a logger is required");
    MO_CHECK(options_.load_asset, "an asset loader is required");
    MO_CHECK(options_.max_voices > 0, "there must be room for a voice");
    ma_engine_config config = ma_engine_config_init();
    config.noDevice = MA_TRUE;
    config.channels = kOutputChannels;
    config.sampleRate = kSampleRate;
    config.gainSmoothTimeInFrames = kFadeFrames;
    MO_CHECK(ma_engine_init(&config, &engine_) == MA_SUCCESS,
             "out of memory for the audio engine");
    bus_volumes_.fill(1);
    for (size_t i = 0; i < groups_.size(); ++i) {
      ma_sound_group_config group = ma_sound_group_config_init_2(&engine_);
      group.volumeSmoothTimeInPCMFrames = kFadeFrames;
      group.flags = MA_SOUND_FLAG_NO_PITCH | MA_SOUND_FLAG_NO_SPATIALIZATION;
      if (i > 0) group.pInitialAttachment = &groups_.front();
      MO_CHECK(ma_sound_group_init_ex(&engine_, &group, &groups_.at(i)) ==
                   MA_SUCCESS,
               "out of memory for the audio engine");
    }
    if (options_.open_device) OpenDevice();
  }

  ~Impl() {
    if (options_.jobs) {
      for (const JobSystem::Handle& job : jobs_) options_.jobs->Wait(job);
    }
    // Nothing may use the engine from here on. The job may still share
    // `opening_`, so its device has to be closed by hand.
    device_.reset();
    if (opening_) opening_->result.reset();
    voices_.clear();
    ended_.clear();
    incoming_.clear();
    working_.clear();
    applied_.clear();
    for (ma_sound_group& group : std::views::reverse(groups_)) {
      ma_sound_group_uninit(&group);
    }
    ma_engine_uninit(&engine_);
  }
  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  VoiceId Play(const AssetRef& asset, const VoiceSettings& given) {
    const std::shared_ptr<AudioClip> clip = FindClip(asset);
    if (!clip) return 0;
    const VoiceSettings settings = Sanitize(given);
    if (std::ssize(voices_) >= options_.max_voices) {
      const auto quietest = std::ranges::min_element(
          voices_, {},
          [this](const auto& entry) { return LoudnessOf(entry.second); });
      if (LoudnessOf(settings) < LoudnessOf(quietest->second)) return 0;
      Stop(quietest->first);
    }
    StatusOr<std::unique_ptr<Sound>> sound =
        Sound::Create(engine_, GroupOf(settings.bus), clip, settings);
    if (!sound.ok()) {
      options_.logger->Error("audio", sound.status().message(),
                             {{"clip", asset.path}});
      return 0;
    }
    const std::shared_ptr<Sound> shared = *std::move(sound);
    Push({.kind = Command::Kind::kStart, .sound = shared});
    voices_.emplace(++last_id_,
                    Voice{.clip = clip, .settings = settings, .sound = shared});
    return last_id_;
  }

  void Stop(VoiceId id) {
    const auto it = voices_.find(id);
    if (it == voices_.end()) return;
    Push({.kind = Command::Kind::kFadeOut, .sound = it->second.sound});
    ended_.push_back(
        {.sound = std::move(it->second.sound), .seconds_left = kStopSeconds});
    voices_.erase(it);
  }

  void StopAll() {
    while (!voices_.empty()) Stop(voices_.begin()->first);
  }

  void SetFrozen(bool frozen) { frozen_ = frozen; }

  void SetPaused(VoiceId id, bool paused) {
    const auto it = voices_.find(id);
    if (it == voices_.end() || it->second.paused == paused) return;
    it->second.paused = paused;
    Push({.kind = paused ? Command::Kind::kFadeOut : Command::Kind::kResume,
          .sound = it->second.sound});
  }

  void Change(VoiceId id, const VoiceSettings& given) {
    const auto it = voices_.find(id);
    if (it == voices_.end()) return;
    const VoiceSettings settings = Sanitize(given);
    if (settings == it->second.settings) return;
    it->second.settings = settings;
    Push({.kind = Command::Kind::kChange,
          .sound = it->second.sound,
          .settings = settings});
  }

  bool IsActive(VoiceId id) const { return voices_.contains(id); }
  bool IsPaused(VoiceId id) const {
    const auto it = voices_.find(id);
    return it != voices_.end() && it->second.paused;
  }
  int active_voices() const { return static_cast<int>(voices_.size()); }

  void SetBusVolume(AudioBus bus, float volume) {
    const float limited = Limit(volume, 0, kMaxVolume, 0);
    bus_volumes_.at(static_cast<size_t>(bus)) = limited;
    Push({.kind = Command::Kind::kBusVolume, .bus = bus, .volume = limited});
  }
  float bus_volume(AudioBus bus) const {
    return bus_volumes_.at(static_cast<size_t>(bus));
  }

  void SetListener(const Mat4& world) {
    const Vec3 position(world[3]);
    const Vec3 forward = -Vec3(world[2]);
    const Vec3 up(world[1]);
    const float size = glm::length(forward) * glm::length(up);
    if (!std::isfinite(size) || size == 0 ||
        !std::isfinite(glm::length(position))) {
      return;
    }
    listener_ = position;
    Push({.kind = Command::Kind::kListener,
          .position = position,
          .forward = forward,
          .up = up});
  }

  void Update(float delta) {
    for (auto it = voices_.begin(); it != voices_.end();) {
      if (Advance(it->second, delta)) {
        ++it;
        continue;
      }
      ended_.push_back(
          {.sound = std::move(it->second.sound), .seconds_left = kEndSeconds});
      it = voices_.erase(it);
    }
    std::erase_if(ended_, [delta](EndedSound& ended) {
      ended.seconds_left -= delta;
      return ended.seconds_left <= 0 || ended.sound->at_end();
    });
    if (options_.jobs) {
      std::erase_if(jobs_, [this](const JobSystem::Handle& job) {
        return options_.jobs->IsDone(job);
      });
    }
    if (options_.open_device) UpdateDevice(delta);
    if (!device_) {
      // Nothing may be mixing, and then nothing else does this. If something
      // is, it does this itself, and could keep the game waiting for long.
      const std::unique_lock lock(mixing_, std::try_to_lock);
      if (lock) ApplyCommands();
    }
    Collect();
  }

  void ForgetClip(const AssetId& clip) { clips_.erase(clip); }

  void Render(std::span<float> samples) {
    MO_CHECK(!options_.open_device, "the device already plays the samples");
    Mix(samples);
  }

 private:
  // ---- Commands -----------------------------------------------------------

  void Push(Command command) {
    Collect();
    const std::scoped_lock lock(queue_);
    incoming_.push_back(std::move(command));
  }

  // Destroys commands that were applied, and with them sounds that nothing else
  // needs any more. That would take too long on the thread that mixes.
  void Collect() {
    std::vector<Command> applied;
    const std::scoped_lock lock(queue_);
    applied.swap(applied_);
  }

  // Needs mixing_. Must be quick, and so never waits for the game: what it
  // cannot get now is there the next time, a few milliseconds later.
  void ApplyCommands() {
    if (!HandBack()) return;
    {
      const std::unique_lock lock(queue_, std::try_to_lock);
      if (!lock) return;
      working_.swap(incoming_);
    }
    for (const Command& command : working_) Apply(command);
    HandBack();
  }

  // Gives the commands that were applied to the game. Returns whether that has
  // worked, so that there is room for more.
  bool HandBack() {
    if (working_.empty()) return true;
    const std::unique_lock lock(queue_, std::try_to_lock);
    if (!lock || !applied_.empty()) return false;
    working_.swap(applied_);
    return true;
  }

  void Apply(const Command& command) {
    switch (command.kind) {
      case Command::Kind::kStart:
        command.sound->Start();
        break;
      case Command::Kind::kChange:
        command.sound->Change(command.settings);
        command.sound->MoveTo(GroupOf(command.settings.bus));
        break;
      case Command::Kind::kFadeOut:
        command.sound->FadeOut();
        break;
      case Command::Kind::kResume:
        command.sound->Resume();
        break;
      case Command::Kind::kBusVolume:
        ma_sound_group_set_volume(&GroupOf(command.bus), command.volume);
        break;
      case Command::Kind::kListener:
        ApplyListener(command.position, command.forward, command.up);
        break;
    }
  }

  void ApplyListener(const Vec3& position, const Vec3& forward,
                     const Vec3& up) {
    ma_engine_listener_set_position(&engine_, 0, position.x, position.y,
                                    position.z);
    ma_engine_listener_set_direction(&engine_, 0, forward.x, forward.y,
                                     forward.z);
    ma_engine_listener_set_world_up(&engine_, 0, up.x, up.y, up.z);
  }

  // Called on the thread of the device.
  void Mix(std::span<float> samples) {
    // The game takes this only without a device, and only for a moment.
    const std::scoped_lock lock(mixing_);
    ApplyCommands();
    const bool frozen = frozen_;
    if (frozen && was_frozen_) {
      std::ranges::fill(samples, 0.0f);
      return;
    }
    ma_engine_read_pcm_frames(&engine_, samples.data(),
                              samples.size() / kOutputChannels, nullptr);
    // A sudden end or start would crackle.
    if (frozen != was_frozen_) {
      const size_t count = samples.size() / kOutputChannels;
      for (size_t i = 0; i < count; ++i) {
        const float progress =
            static_cast<float>(i + 1) / static_cast<float>(count);
        const float volume = frozen ? 1 - progress : progress;
        for (float& sample :
             samples.subspan(i * kOutputChannels, kOutputChannels)) {
          sample *= volume;
        }
      }
    }
    was_frozen_ = frozen;
  }

  void Run(std::function<void()> work) {
    if (options_.jobs) {
      jobs_.push_back(options_.jobs->Submit(std::move(work)));
    } else {
      work();
    }
  }

  ma_sound_group& GroupOf(AudioBus bus) {
    return groups_.at(static_cast<size_t>(bus));
  }

  // Null if it cannot be loaded. That is logged the first time.
  std::shared_ptr<AudioClip> FindClip(const AssetRef& asset) {
    if (asset.id.is_nil()) return nullptr;
    const auto [it, is_new] = clips_.try_emplace(asset.id);
    if (!is_new) return it->second;
    StatusOr<std::shared_ptr<AudioClip>> clip = Load(asset.id);
    if (!clip.ok()) {
      options_.logger->Error("audio", clip.status().message(),
                             {{"clip", asset.path}});
      return nullptr;
    }
    it->second = *clip;
    // Until this is done, the sound is decoded while it plays.
    if ((*clip)->is_short()) Run([clip = *clip] { clip->Decode(); });
    return *std::move(clip);
  }

  StatusOr<std::shared_ptr<AudioClip>> Load(const AssetId& id) const {
    MO_ASSIGN_OR_RETURN(const std::string file, options_.load_asset(id));
    MO_ASSIGN_OR_RETURN(std::string source,
                        DecodeOriginalFile(file, AssetType::kAudio));
    return AudioClip::Open(std::move(source));
  }

  // How loud it is for the player, compared to others.
  float LoudnessOf(const VoiceSettings& settings) const {
    float loudness = settings.volume * bus_volume(AudioBus::kMaster);
    if (settings.bus != AudioBus::kMaster) loudness *= bus_volume(settings.bus);
    if (settings.position) {
      const float distance = glm::distance(*settings.position, listener_);
      loudness *=
          1 - std::clamp((distance - settings.min_distance) /
                             (settings.max_distance - settings.min_distance),
                         0.0f, 1.0f);
    }
    return loudness;
  }
  float LoudnessOf(const Voice& voice) const {
    return voice.paused ? 0 : LoudnessOf(voice.settings);
  }

  // Returns whether it still plays.
  static bool Advance(Voice& voice, float delta) {
    if (voice.paused) return true;
    voice.position += double{delta} * voice.settings.pitch;
    const double length = voice.clip->seconds();
    if (voice.position < length) return true;
    if (!voice.settings.loop) return false;
    voice.position = std::fmod(voice.position, length);
    return true;
  }

  // ---- Device -------------------------------------------------------------

  void OpenDevice() {
    opening_ = std::make_shared<Opening>();
    Run([this, opening = opening_] {
      StatusOr<std::unique_ptr<AudioDevice>> device =
          AudioDevice::Open([this](std::span<float> samples) { Mix(samples); });
      const std::scoped_lock lock(opening->mutex);
      opening->result = std::move(device);
    });
  }

  void UpdateDevice(float delta) {
    if (opening_) {
      const std::shared_ptr<Opening> opening = opening_;
      const std::scoped_lock lock(opening->mutex);
      if (!opening->result) return;
      if (opening->result->ok()) {
        device_ = **std::move(opening->result);
        options_.logger->Info("audio", "using " + device_->name());
        reported_ = false;
      } else if (!reported_) {
        reported_ = true;  // Once, although it is tried again and again.
        options_.logger->Warning(
            "audio",
            "there is no sound: " + opening->result->status().message());
      }
      opening->result.reset();
      opening_.reset();
      retry_seconds_ = kRetrySeconds;
      return;
    }
    if (device_ && device_->is_lost()) {
      device_.reset();
      retry_seconds_ = kReopenSeconds;
    }
    if (device_) return;
    retry_seconds_ -= delta;
    if (retry_seconds_ <= 0) OpenDevice();
  }

  const Options options_;
  ma_engine engine_ = {};
  // By AudioBus. The others are attached to the first.
  std::array<ma_sound_group, 3> groups_ = {};
  std::array<float, 3> bus_volumes_ = {};
  Vec3 listener_ = Vec3(0);

  std::map<AssetId, std::shared_ptr<AudioClip>> clips_;
  std::map<VoiceId, Voice> voices_;
  VoiceId last_id_ = 0;
  std::vector<EndedSound> ended_;
  std::vector<JobSystem::Handle> jobs_;  // Those that may not be done yet.

  // Held while miniaudio works, other than to create and destroy sounds.
  std::mutex mixing_;
  bool was_frozen_ = false;  // In the last call of Mix. Guarded by mixing_.
  std::atomic<bool> frozen_ = false;
  std::vector<Command> working_;   // Those being applied. Guarded by mixing_.
  std::mutex queue_;               // Only held for a moment.
  std::vector<Command> incoming_;  // Guarded by queue_.
  std::vector<Command> applied_;   // Guarded by queue_.

  std::shared_ptr<Opening> opening_;  // Null while no job opens a device.
  std::unique_ptr<AudioDevice> device_;
  double retry_seconds_ = 0;
  bool reported_ = false;  // That there is no device.
};

AudioMixer::AudioMixer(Options options)
    : impl_(std::make_unique<Impl>(std::move(options))) {}
AudioMixer::~AudioMixer() = default;

VoiceId AudioMixer::Play(const AssetRef& clip, const VoiceSettings& settings) {
  return impl_->Play(clip, settings);
}
void AudioMixer::Stop(VoiceId voice) { impl_->Stop(voice); }
void AudioMixer::SetPaused(VoiceId voice, bool paused) {
  impl_->SetPaused(voice, paused);
}
void AudioMixer::Change(VoiceId voice, const VoiceSettings& settings) {
  impl_->Change(voice, settings);
}
void AudioMixer::StopAll() { impl_->StopAll(); }
void AudioMixer::SetFrozen(bool frozen) { impl_->SetFrozen(frozen); }
bool AudioMixer::IsActive(VoiceId voice) const {
  return impl_->IsActive(voice);
}
bool AudioMixer::IsPaused(VoiceId voice) const {
  return impl_->IsPaused(voice);
}
int AudioMixer::active_voices() const { return impl_->active_voices(); }
void AudioMixer::SetBusVolume(AudioBus bus, float volume) {
  impl_->SetBusVolume(bus, volume);
}
float AudioMixer::bus_volume(AudioBus bus) const {
  return impl_->bus_volume(bus);
}
void AudioMixer::SetListener(const Mat4& world) { impl_->SetListener(world); }
void AudioMixer::Update(float delta) { impl_->Update(delta); }
void AudioMixer::ForgetClip(const AssetId& clip) { impl_->ForgetClip(clip); }
void AudioMixer::Render(std::span<float> samples) { impl_->Render(samples); }

}  // namespace moengine
