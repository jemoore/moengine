#include "moengine/audio/audio_world.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

#include "clips.h"
#include "moengine/core/log.h"
#include "moengine/scene/components.h"

namespace moengine {
namespace {

class AudioWorldTest : public testing::Test {
 protected:
  AudioWorldTest() { RegisterAudioComponents(components_); }

  Entity Add(const AudioSource& source, const Vec3& position = Vec3(0)) {
    const Entity entity = scene_.Create("source");
    scene_.Set(entity, Transform{.position = position});
    scene_.Set(entity, source);
    return entity;
  }
  void Update(float delta = 0.01f) {
    world_->Update(camera_);
    mixer_.Update(delta);
  }
  std::vector<float> Listen() {
    std::vector<float> samples(size_t{4800} * 2);
    mixer_.Render(samples);
    return {samples.end() - 2, samples.end()};
  }

  const AssetRef clip_{.id = AssetId::Random(), .path = "a.wav"};
  const AssetRef other_{.id = AssetId::Random(), .path = "b.wav"};
  Logger logger_;
  AudioMixer mixer_{
      {.logger = &logger_,
       .load_asset =
           [this](const AssetId& id) {
             return StatusOr<std::string>(
                 CookWav(id == clip_.id ? 1 : 9, [](double) { return 0.5; }));
           },
       .open_device = false}};
  ComponentRegistry components_;
  Scene scene_{components_};
  std::optional<AudioWorld> world_{std::in_place, scene_, mixer_};
  std::optional<Mat4> camera_;
};

TEST_F(AudioWorldTest, StartsSources) {
  const Entity now = Add({.clip = clip_});
  const Entity later = Add({.clip = clip_, .play_on_start = false});
  EXPECT_FALSE(world_->IsPlaying(now));
  Update();
  EXPECT_TRUE(world_->IsPlaying(now));
  EXPECT_FALSE(world_->IsPlaying(later));
  world_->Play(later);
  EXPECT_TRUE(world_->IsPlaying(later));
  Update(2);
  EXPECT_FALSE(world_->IsPlaying(now));  // It does not start again.
  Update();
  EXPECT_FALSE(world_->IsPlaying(now));
}

TEST_F(AudioWorldTest, PausesAndStops) {
  const Entity entity = Add({.clip = clip_});
  Update(0.6f);
  world_->Pause(entity);
  EXPECT_FALSE(world_->IsPlaying(entity));
  Update(5);
  world_->Play(entity);
  Update(0.3f);
  EXPECT_TRUE(world_->IsPlaying(entity));
  Update(0.2f);
  EXPECT_FALSE(world_->IsPlaying(entity));
  world_->Play(entity);  // From the beginning.
  Update(0.6f);
  EXPECT_TRUE(world_->IsPlaying(entity));
  world_->Play(entity);  // Again, although it still plays.
  Update(0.6f);
  EXPECT_TRUE(world_->IsPlaying(entity));
  EXPECT_EQ(mixer_.active_voices(), 1);
  world_->Stop(entity);
  EXPECT_FALSE(world_->IsPlaying(entity));

  // Before it has started.
  const Entity silent = Add({.clip = clip_});
  world_->Stop(silent);
  Update();
  EXPECT_FALSE(world_->IsPlaying(silent));
}

TEST_F(AudioWorldTest, FollowsComponents) {
  const Entity entity = Add({.clip = clip_, .loop = true, .spatial = false});
  Update();
  EXPECT_NEAR(Listen()[0], 0.5f, 0.001f);
  scene_.Edit<AudioSource>(entity,
                           [](AudioSource& source) { source.volume = 0.5f; });
  Update();
  EXPECT_NEAR(Listen()[0], 0.25f, 0.001f);
  // Another clip, which is longer.
  scene_.Edit<AudioSource>(entity, [&](AudioSource& source) {
    source.clip = other_;
    source.loop = false;
  });
  Update();
  Update(5);
  EXPECT_TRUE(world_->IsPlaying(entity));
  EXPECT_EQ(mixer_.active_voices(), 1);
  scene_.Remove<AudioSource>(entity);
  Update();
  EXPECT_EQ(mixer_.active_voices(), 0);
  EXPECT_FALSE(world_->IsPlaying(entity));
}

TEST_F(AudioWorldTest, StopsWithTheEntityAndTheScene) {
  const Entity entity = Add({.clip = clip_, .loop = true});
  Add({.clip = clip_, .loop = true});
  Update();
  EXPECT_EQ(mixer_.active_voices(), 2);
  scene_.Destroy(entity);
  Update();
  EXPECT_EQ(mixer_.active_voices(), 1);
  world_.reset();
  EXPECT_EQ(mixer_.active_voices(), 0);
}

TEST_F(AudioWorldTest, HearsFromTheListenerOrTheCamera) {
  const Entity source =
      Add({.clip = clip_, .loop = true, .min_distance = 10, .max_distance = 20},
          Vec3(5, 0, 0));
  camera_ = Mat4(1);
  Update();
  std::vector<float> level = Listen();
  EXPECT_GT(level[1], level[0]);
  const Entity listener = scene_.Create("ears");
  scene_.Set(listener, Transform{.position = Vec3(10, 0, 0)});
  scene_.Set(listener, AudioListener{});
  Update();
  level = Listen();
  EXPECT_GT(level[0], level[1]);
  scene_.Edit<Transform>(source, [](Transform& transform) {
    transform.position = Vec3(15, 0, 0);
  });
  Update();
  level = Listen();
  EXPECT_GT(level[1], level[0]);
  // The first one in the hierarchy counts, not the first that was created.
  const Entity parent = scene_.Create("parent");
  ASSERT_EQ(scene_.SetParent(listener, parent), OkStatus());
  const Entity other = scene_.Create("other ears", parent);
  scene_.Set(other, Transform{.position = Vec3(18, 0, 0)});
  scene_.Set(other, AudioListener{});
  Update();
  level = Listen();
  EXPECT_GT(level[1], level[0]);
  scene_.Destroy(listener);
  Update();
  level = Listen();
  EXPECT_GT(level[0], level[1]);
}

TEST_F(AudioWorldTest, StartsInTheOrderOfTheHierarchy) {
  // With room for one, the last of equally loud ones is left.
  AudioMixer small({.logger = &logger_,
                    .load_asset =
                        [](const AssetId&) {
                          return StatusOr<std::string>(CookWav(1, Tone));
                        },
                    .open_device = false,
                    .max_voices = 1});
  AudioWorld world(scene_, small);
  Add({.clip = clip_});
  const Entity last = Add({.clip = clip_});
  Add({.clip = clip_});
  ASSERT_EQ(scene_.SetParent(last, scene_.Create("end")), OkStatus());
  world.Update({});
  EXPECT_TRUE(world.IsPlaying(last));
}

TEST_F(AudioWorldTest, EntitiesWithoutSound) {
  const Entity entity = scene_.Create("none");
  Add({});  // Without a clip.
  world_->Play(entity);
  world_->Pause(entity);
  world_->Stop(entity);
  Update();
  EXPECT_FALSE(world_->IsPlaying(entity));
}

}  // namespace
}  // namespace moengine
