#include "moengine/audio/audio_mixer.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "clips.h"
#include "moengine/core/job_system.h"
#include "moengine/core/log.h"

namespace moengine {
namespace {

using testing::HasSubstr;
using testing::SizeIs;

constexpr float kFrame = 1.0f / 60;

struct Level {
  float left = 0;
  float right = 0;
};

class AudioMixerTest : public testing::Test {
 protected:
  AudioMixerTest() {
    logger_.AddSink(log_);
    Create(64, nullptr);
  }

  void Create(int max_voices, JobSystem* jobs) {
    mixer_ = std::make_unique<AudioMixer>(AudioMixer::Options{
        .logger = &logger_,
        .jobs = jobs,
        .load_asset = [this](const AssetId& id) -> StatusOr<std::string> {
          ++loads_;
          const auto it = files_.find(id);
          if (it == files_.end()) {
            return Status(StatusCode::kNotFound, "the asset is missing");
          }
          return it->second;
        },
        .open_device = false,
        .max_voices = max_voices});
  }

  AssetRef Clip(double seconds, const std::function<double(double)>& sample) {
    const AssetRef asset{.id = AssetId::Random(), .path = "clip.wav"};
    files_[asset.id] = CookWav(seconds, sample);
    return asset;
  }
  // The same value all the time, so that every sample says how loud it is.
  AssetRef Constant(double seconds) {
    return Clip(seconds, [](double) { return 0.5; });
  }

  std::vector<float> Render(double seconds) {
    std::vector<float> samples(
        static_cast<size_t>(std::lround(seconds * 48'000)) * 2);
    mixer_->Render(samples);
    return samples;
  }
  // Adds those on the left.
  void Append(double seconds, std::vector<float>& to) {
    const std::vector<float> samples = Render(seconds);
    for (size_t i = 0; i < samples.size(); i += 2) to.push_back(samples[i]);
  }
  // Skips changes that take a moment, and returns the last samples.
  Level Listen() {
    const std::vector<float> samples = Render(0.05);
    return {.left = samples[samples.size() - 2], .right = samples.back()};
  }

  Logger logger_;
  const std::shared_ptr<MemoryLogSink> log_ =
      std::make_shared<MemoryLogSink>(100);
  std::map<AssetId, std::string> files_;
  std::atomic<int> loads_ = 0;
  std::unique_ptr<AudioMixer> mixer_;
};

TEST_F(AudioMixerTest, PlaysTheSamples) {
  EXPECT_EQ(Listen().left, 0);
  mixer_->Play(Clip(0.5, Tone), {});
  const std::vector<float> samples = Render(0.5);
  // The conversion of the pitch delays everything by one sample.
  for (size_t i = 1; i < samples.size() / 2; ++i) {
    const auto expected =
        static_cast<float>(Tone(static_cast<double>(i - 1) / 48'000));
    ASSERT_NEAR(samples[2 * i], expected, 0.001f) << i;
    ASSERT_EQ(samples[2 * i], samples[2 * i + 1]) << i;
  }
  EXPECT_EQ(Listen().left, 0);
}

TEST_F(AudioMixerTest, LongSoundsAreTheSame) {
  // Too long to be kept in memory.
  mixer_->Play(Clip(11, Tone), {});
  const std::vector<float> samples = Render(11);
  // The conversion of the pitch delays everything by one sample.
  for (size_t i = 1; i < samples.size() / 2; ++i) {
    const auto expected =
        static_cast<float>(Tone(static_cast<double>(i - 1) / 48'000));
    ASSERT_NEAR(samples[2 * i], expected, 0.001f) << i;
  }
}

TEST_F(AudioMixerTest, EndsByTheTimeOfTheGame) {
  const VoiceId voice = mixer_->Play(Constant(0.5), {});
  const VoiceId fast = mixer_->Play(Constant(0.5), {.pitch = 2});
  const VoiceId loop = mixer_->Play(Constant(0.5), {.loop = true});
  mixer_->Update(0.2f);
  EXPECT_TRUE(mixer_->IsActive(fast));
  mixer_->Update(0.1f);
  EXPECT_FALSE(mixer_->IsActive(fast));
  EXPECT_TRUE(mixer_->IsActive(voice));
  mixer_->Update(0.3f);
  EXPECT_FALSE(mixer_->IsActive(voice));
  mixer_->Update(100);
  EXPECT_TRUE(mixer_->IsActive(loop));
  EXPECT_EQ(mixer_->active_voices(), 1);
}

TEST_F(AudioMixerTest, Loops) {
  mixer_->Play(Constant(0.1), {.loop = true});
  const std::vector<float> samples = Render(1);
  EXPECT_NEAR(*std::min_element(samples.begin() + 2, samples.end()), 0.5f,
              0.001f);
}

TEST_F(AudioMixerTest, VolumesMultiply) {
  const VoiceId voice =
      mixer_->Play(Constant(5), {.volume = 0.5f, .bus = AudioBus::kMusic});
  EXPECT_NEAR(Render(0.001)[2], 0.25f, 0.001f);  // Without a ramp at first.
  mixer_->SetBusVolume(AudioBus::kSfx, 0);
  EXPECT_NEAR(Listen().left, 0.25f, 0.001f);
  mixer_->SetBusVolume(AudioBus::kMusic, 0.5f);
  EXPECT_NEAR(Listen().left, 0.125f, 0.001f);
  mixer_->SetBusVolume(AudioBus::kMaster, 2);
  EXPECT_NEAR(Listen().left, 0.25f, 0.001f);
  EXPECT_EQ(mixer_->bus_volume(AudioBus::kMaster), 2);
  // To another bus, while it plays.
  mixer_->Change(voice, {.volume = 0.5f, .bus = AudioBus::kSfx});
  EXPECT_NEAR(Listen().left, 0, 0.001f);
  mixer_->Change(voice, {.volume = 0.5f, .bus = AudioBus::kMaster});
  EXPECT_NEAR(Listen().left, 0.5f, 0.001f);
}

TEST_F(AudioMixerTest, NothingClicks) {
  const VoiceId voice = mixer_->Play(Constant(50), {});
  Listen();
  std::vector<float> all;
  const auto listen = [&] { Append(0.05, all); };
  listen();
  mixer_->SetPaused(voice, true);
  Append(0.002, all);
  mixer_->SetPaused(voice, false);
  listen();
  EXPECT_NEAR(all.back(), 0.5f, 0.001f);
  mixer_->Change(voice, {.volume = 0.2f});
  listen();
  mixer_->SetBusVolume(AudioBus::kSfx, 0.5f);
  listen();
  mixer_->SetBusVolume(AudioBus::kMaster, 0.5f);
  listen();
  mixer_->SetPaused(voice, true);
  listen();
  EXPECT_EQ(all.back(), 0);
  mixer_->SetPaused(voice, false);
  listen();
  EXPECT_NEAR(all.back(), 0.025f, 0.001f);
  mixer_->SetPaused(voice, true);
  Append(0.002, all);
  mixer_->SetPaused(voice, false);
  listen();
  EXPECT_NEAR(all.back(), 0.025f, 0.001f);
  mixer_->Change(voice, {.volume = 2});
  listen();
  mixer_->Stop(voice);
  listen();
  EXPECT_EQ(all.back(), 0);
  float largest = 0;
  for (size_t i = 1; i < all.size(); ++i) {
    largest = std::max(largest, std::abs(all[i] - all[i - 1]));
  }
  EXPECT_LT(largest, 0.01f);
}

TEST_F(AudioMixerTest, PausedSoundsContinueWhereTheyWere) {
  // Gets louder all the time.
  const VoiceId voice = mixer_->Play(Clip(1, [](double t) { return t; }), {});
  EXPECT_NEAR(Render(0.3).back(), 0.3f, 0.001f);
  mixer_->SetPaused(voice, true);
  EXPECT_TRUE(mixer_->IsPaused(voice));
  Render(3);
  mixer_->Update(3);
  EXPECT_TRUE(mixer_->IsActive(voice));
  mixer_->SetPaused(voice, false);
  EXPECT_FALSE(mixer_->IsPaused(voice));
  EXPECT_NEAR(Render(0.1).back(), 0.41f, 0.005f);  // It faded for 10 ms.
}

TEST_F(AudioMixerTest, EverythingCanBeFrozen) {
  // Gets louder all the time.
  const VoiceId voice = mixer_->Play(Clip(1, [](double t) { return t; }), {});
  EXPECT_NEAR(Render(0.3).back(), 0.3f, 0.001f);
  mixer_->SetFrozen(true);
  // Fades out in one go.
  const std::vector<float> end = Render(0.1);
  EXPECT_NEAR(end.front(), 0.3f, 0.01f);
  EXPECT_NEAR(end.back(), 0, 1e-6f);
  EXPECT_THAT(Render(1), testing::Each(0.0f));
  EXPECT_TRUE(mixer_->IsActive(voice));
  EXPECT_FALSE(mixer_->IsPaused(voice));
  mixer_->SetFrozen(false);
  const std::vector<float> start = Render(0.1);
  EXPECT_NEAR(start.front(), 0, 0.01f);
  EXPECT_NEAR(start.back(), 0.5f, 0.001f);
}

TEST_F(AudioMixerTest, SoundsHaveAPlace) {
  const VoiceId voice = mixer_->Play(
      Constant(50),
      {.position = Vec3(5, 0, 0), .min_distance = 10, .max_distance = 20});
  Level level = Listen();
  EXPECT_GT(level.right, 2 * level.left);
  // Seen from behind, it is on the other side.
  mixer_->SetListener(
      glm::rotate(Mat4(1), glm::radians(180.0f), Vec3(0, 1, 0)));
  level = Listen();
  EXPECT_GT(level.left, 2 * level.right);
  mixer_->SetListener(Mat4(1));

  const float full = Listen().right;
  const auto at = [&](const Vec3& position) {
    mixer_->Change(
        voice, {.position = position, .min_distance = 10, .max_distance = 20});
    return Listen().right;
  };
  EXPECT_NEAR(at({9, 0, 0}), full, 0.001f);
  EXPECT_NEAR(at({15, 0, 0}), full / 2, 0.001f);
  EXPECT_NEAR(at({20, 0, 0}), 0, 0.001f);
  EXPECT_NEAR(at({500, 0, 0}), 0, 0.001f);
  // Also relative to the listener.
  mixer_->SetListener(glm::translate(Mat4(1), Vec3(500 - 15, 0, 0)));
  EXPECT_NEAR(Listen().right, full / 2, 0.001f);
}

TEST_F(AudioMixerTest, TheQuietestVoiceEndsFirst) {
  Create(3, nullptr);
  const AssetRef clip = Constant(50);
  const VoiceId far = mixer_->Play(
      clip,
      {.position = Vec3(40, 0, 0), .min_distance = 1, .max_distance = 50});
  const VoiceId loud = mixer_->Play(clip, {.volume = 0.9f});
  const VoiceId quiet = mixer_->Play(clip, {.volume = 0.5f});
  EXPECT_EQ(mixer_->Play(clip, {.volume = 0.01f}), 0);
  const VoiceId next = mixer_->Play(clip, {.volume = 0.6f});
  EXPECT_NE(next, 0);
  EXPECT_FALSE(mixer_->IsActive(far));
  mixer_->SetPaused(loud, true);
  EXPECT_NE(mixer_->Play(clip, {.volume = 0.1f}), 0);
  EXPECT_FALSE(mixer_->IsActive(loud));
  EXPECT_TRUE(mixer_->IsActive(quiet));
  EXPECT_EQ(mixer_->active_voices(), 3);
  mixer_->StopAll();
  EXPECT_EQ(mixer_->active_voices(), 0);
  EXPECT_EQ(Listen().left, 0);
}

TEST_F(AudioMixerTest, MissingClipsAreReportedOnce) {
  const AssetRef missing{.id = AssetId::Random(), .path = "gone.wav"};
  EXPECT_EQ(mixer_->Play(missing, {}), 0);
  EXPECT_EQ(mixer_->Play(missing, {}), 0);
  EXPECT_EQ(mixer_->Play({}, {}), 0);
  ASSERT_THAT(log_->Entries(), SizeIs(1));
  EXPECT_THAT(log_->Entries()[0].message, HasSubstr("the asset is missing"));
  // After the file was added.
  files_[missing.id] = CookWav(1, Tone);
  mixer_->ForgetClip(missing.id);
  EXPECT_NE(mixer_->Play(missing, {}), 0);
  mixer_->Play(missing, {});
  EXPECT_EQ(loads_, 2);
}

TEST_F(AudioMixerTest, WrongNumbersDoNoHarm) {
  const AssetRef clip = Clip(1, Tone);
  constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
  constexpr float kInfinity = std::numeric_limits<float>::infinity();
  for (const float wrong : {kNan, kInfinity, -kInfinity, -1.0f, 0.0f, 1e30f}) {
    mixer_->Play(clip, {.volume = wrong,
                        .pitch = wrong,
                        .loop = true,
                        .position = Vec3(wrong, 0, 0),
                        .min_distance = wrong,
                        .max_distance = wrong});
    mixer_->SetListener(Mat4(wrong));
    mixer_->SetBusVolume(AudioBus::kSfx, wrong);
    mixer_->Update(kFrame);
    for (const float sample : Render(0.05)) ASSERT_TRUE(std::isfinite(sample));
  }
  // Voices that are long gone.
  mixer_->Stop(0);
  mixer_->SetPaused(12345, true);
  mixer_->Change(12345, {});
  EXPECT_FALSE(mixer_->IsPaused(12345));
}

// Machines for tests may have no sound card, which must do no harm.
TEST_F(AudioMixerTest, WorksWithOrWithoutADevice) {
  JobSystem jobs(1);
  const AssetRef clip = Constant(50);
  for (const bool in_background : {false, true}) {
    AudioMixer mixer(
        {.logger = &logger_,
         .jobs = in_background ? &jobs : nullptr,
         .load_asset = [&](const AssetId& id) -> StatusOr<std::string> {
           return files_.at(id);
         }});
    mixer.SetBusVolume(AudioBus::kMaster, 0);  // Nobody should hear this.
    const VoiceId voice = mixer.Play(clip, {.loop = true});
    // Long enough to try again.
    for (int i = 0; i < 1200; ++i) mixer.Update(kFrame);
    EXPECT_TRUE(mixer.IsActive(voice));
  }
  // It says once whether there is one.
  EXPECT_GE(log_->Entries().size(), 1);
  EXPECT_LE(log_->Entries().size(), 2);
}

TEST_F(AudioMixerTest, CanEndBeforeTheDeviceIsOpen) {
  JobSystem jobs(1);
  for (int i = 0; i < 3; ++i) {
    AudioMixer mixer({.logger = &logger_,
                      .jobs = &jobs,
                      .load_asset = [&](const AssetId& id) {
                        return StatusOr<std::string>(files_.at(id));
                      }});
    mixer.Update(kFrame);
  }
}

// Another thread mixes, as with a sound card.
TEST_F(AudioMixerTest, WorksWhileSoundsAreMixed) {
  JobSystem jobs(2);
  Create(8, &jobs);
  const std::vector<AssetRef> clips = {Clip(0.05, Tone), Clip(0.3, Tone),
                                       Clip(12, Tone)};
  std::atomic<bool> stop = false;
  const JobSystem::Handle mixing = jobs.Submit([&] {
    std::vector<float> samples(size_t{480} * 2);
    while (!stop) mixer_->Render(samples);
  });
  for (int i = 0; i < 500; ++i) {
    const auto number = static_cast<float>(i);
    const VoiceSettings settings{
        .volume = 0.1f,
        .pitch = 1 + number / 500,
        .loop = i % 7 == 0,
        .bus = i % 2 == 0 ? AudioBus::kSfx : AudioBus::kMusic,
        .position = Vec3(number / 10, 0, 1)};
    const VoiceId voice =
        mixer_->Play(clips[static_cast<size_t>(i) % clips.size()], settings);
    mixer_->SetPaused(voice - 1, i % 3 == 0);
    mixer_->Change(voice - 2, settings);
    mixer_->SetListener(glm::translate(Mat4(1), Vec3(0, number, 0)));
    mixer_->SetBusVolume(AudioBus::kSfx, number / 500);
    if (i % 5 == 0) mixer_->Stop(voice - 3);
    mixer_->Update(kFrame);
  }
  stop = true;
  jobs.Wait(mixing);
  mixer_.reset();
}

}  // namespace
}  // namespace moengine
