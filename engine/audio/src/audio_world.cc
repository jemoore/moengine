#include "moengine/audio/audio_world.h"

#include <utility>
#include <vector>

namespace moengine {

AudioWorld::AudioWorld(const Scene& scene, AudioMixer& mixer)
    : scene_(scene), mixer_(mixer) {}

AudioWorld::~AudioWorld() {
  for (const auto& [entity, source] : sources_) mixer_.Stop(source.voice);
}

void AudioWorld::Update(const std::optional<Mat4>& camera) {
  std::vector<Entity> listeners;
  scene_.ForEach<AudioListener>([&](Entity entity, const AudioListener&) {
    listeners.push_back(entity);
  });
  std::vector<Entity> added;
  scene_.ForEach<AudioSource>([&](Entity entity, const AudioSource&) {
    if (!sources_.contains(entity)) added.push_back(entity);
  });
  // Only then does the order matter, which takes longer to find out.
  if (listeners.size() > 1 || added.size() > 1) {
    listeners.clear();
    added.clear();
    for (const Entity entity : scene_.InOrder()) {
      if (scene_.TryGet<AudioListener>(entity)) listeners.push_back(entity);
      if (scene_.TryGet<AudioSource>(entity) && !sources_.contains(entity)) {
        added.push_back(entity);
      }
    }
  }
  std::optional<Mat4> listener = camera;
  if (!listeners.empty()) listener = scene_.WorldMatrix(listeners.front());
  // First, because it decides which sounds are the quietest.
  if (listener) mixer_.SetListener(*listener);

  for (auto it = sources_.begin(); it != sources_.end();) {
    auto& [entity, source] = *it;
    const AudioSource* const component =
        scene_.IsAlive(entity) ? scene_.TryGet<AudioSource>(entity) : nullptr;
    if (!component) {
      mixer_.Stop(source.voice);
      it = sources_.erase(it);
      continue;
    }
    if (source.clip != component->clip) {
      const bool was_playing = IsPlaying(entity);
      mixer_.Stop(source.voice);
      source = {.clip = component->clip};
      if (was_playing) Start(entity, *component, source);
    } else {
      mixer_.Change(source.voice, SettingsOf(entity, *component));
    }
    ++it;
  }
  for (const Entity entity : added) {
    const auto& component = *scene_.TryGet<AudioSource>(entity);
    Source& source = sources_[entity];
    source.clip = component.clip;
    if (component.play_on_start) Start(entity, component, source);
  }
}

void AudioWorld::Play(Entity entity) {
  const auto* const component = scene_.TryGet<AudioSource>(entity);
  if (!component) return;
  Source& source = sources_[entity];
  if (source.clip == component->clip && mixer_.IsPaused(source.voice)) {
    mixer_.SetPaused(source.voice, false);
    return;
  }
  Start(entity, *component, source);
}

void AudioWorld::Pause(Entity entity) {
  const auto it = sources_.find(entity);
  if (it != sources_.end()) mixer_.SetPaused(it->second.voice, true);
}

void AudioWorld::Stop(Entity entity) {
  // Also one that would only start in the next Update.
  if (!scene_.TryGet<AudioSource>(entity)) return;
  mixer_.Stop(sources_[entity].voice);
}

bool AudioWorld::IsPlaying(Entity entity) const {
  const auto it = sources_.find(entity);
  return it != sources_.end() && mixer_.IsActive(it->second.voice) &&
         !mixer_.IsPaused(it->second.voice);
}

VoiceSettings AudioWorld::SettingsOf(Entity entity,
                                     const AudioSource& source) const {
  VoiceSettings settings{.volume = source.volume,
                         .pitch = source.pitch,
                         .loop = source.loop,
                         .bus = source.bus,
                         .min_distance = source.min_distance,
                         .max_distance = source.max_distance};
  if (source.spatial) settings.position = Vec3(scene_.WorldMatrix(entity)[3]);
  return settings;
}

void AudioWorld::Start(Entity entity, const AudioSource& component,
                       Source& source) {
  mixer_.Stop(source.voice);
  source.clip = component.clip;
  source.voice = mixer_.Play(component.clip, SettingsOf(entity, component));
}

}  // namespace moengine
