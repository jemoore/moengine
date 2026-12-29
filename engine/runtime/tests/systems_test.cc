#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "moengine/assets/original_file.h"
#include "moengine/audio/audio_mixer.h"
#include "moengine/audio/components.h"
#include "moengine/core/job_system.h"
#include "moengine/core/log.h"
#include "moengine/physics/components.h"
#include "moengine/platform/input.h"
#include "moengine/renderer/components.h"
#include "moengine/runtime/audio_system.h"
#include "moengine/runtime/engine.h"
#include "moengine/runtime/input_system.h"
#include "moengine/runtime/physics_system.h"
#include "moengine/runtime/render_system.h"
#include "moengine/runtime/script_system.h"
#include "moengine/script/script_component.h"
#include "moengine/script/script_runner.h"

namespace moengine {
namespace {

using std::chrono::microseconds;
using testing::IsEmpty;
using testing::SizeIs;

// The place of the only object that is drawn.
Mat4 PlaceIn(const RenderScene& drawn) {
  EXPECT_THAT(drawn.objects, SizeIs(1));
  return drawn.objects.empty() ? Mat4(0) : drawn.objects[0].world_from_object;
}

class SystemsTest : public testing::Test {
 protected:
  SystemsTest() {
    RegisterPhysicsComponents(components_);
    RegisterRendererComponents(components_);
    auto physics = std::make_unique<PhysicsSystem>(PhysicsWorld::Options{
        .logger = &logger_,
        .load_asset = [](const AssetId&) -> StatusOr<std::string> {
          return Status(StatusCode::kNotFound, "there are no assets");
        },
        .gravity = Vec3(0)});
    physics_ = physics.get();
    engine_.AddSystem(std::move(physics));
    engine_.AddSystem(std::make_unique<RenderSystem>(
        [this](const RenderScene& scene) {
          drawn_ = scene;
          return draw_status_;
        },
        physics_, nullptr));
  }

  Entity AddObject(Scene& scene, const Vec3& position,
                   Entity parent = kNullEntity) {
    const Entity entity = scene.Create("object", parent);
    scene.Set(entity, Transform{.position = position});
    scene.Set(entity, MeshRenderer{.mesh = {AssetId::Random()}});
    return entity;
  }
  // Moves by 1/60 m per step.
  Entity AddMovingBall(Scene& scene, const Vec3& position) {
    const Entity ball = AddObject(scene, position);
    scene.Set(ball, SphereCollider());
    scene.Set(ball, RigidBody{.linear_damping = 0, .angular_damping = 0});
    EXPECT_EQ(physics_->world().SetVelocity(ball, {1, 0, 0}), OkStatus());
    return ball;
  }
  float DrawnX() const { return PlaceIn(drawn_)[3].x; }

  ComponentRegistry components_;
  Logger logger_;
  Engine engine_{components_, logger_};
  PhysicsSystem* physics_ = nullptr;
  RenderScene drawn_;
  Status draw_status_;
};

TEST_F(SystemsTest, StepsDrawTheCurrentState) {
  const Entity ball = AddMovingBall(engine_.scene(), {0, 0, 0});
  ASSERT_EQ(engine_.Step(60), OkStatus());
  EXPECT_NEAR(DrawnX(), 1, 1e-4f);
  EXPECT_EQ(PlaceIn(drawn_), engine_.scene().WorldMatrix(ball));
}

TEST_F(SystemsTest, MovesSteadilyAtAnyFrameRate) {
  AddMovingBall(engine_.scene(), {0, 0, 0});
  // 144 frames per second.
  constexpr microseconds kFrame(6944);
  constexpr float kPerFrame = 0.006944f;
  for (int i = 0; i < 20; ++i) ASSERT_EQ(engine_.Tick(kFrame), OkStatus());
  float previous = DrawnX();
  for (int i = 0; i < 100; ++i) {
    ASSERT_EQ(engine_.Tick(kFrame), OkStatus());
    EXPECT_NEAR(DrawnX() - previous, kPerFrame, 1e-4f) << i;
    previous = DrawnX();
  }
}

TEST_F(SystemsTest, ReplacingTheSceneStartsAgain) {
  AddMovingBall(engine_.scene(), {0, 0, 0});
  ASSERT_EQ(engine_.Step(3), OkStatus());
  auto scene = std::make_unique<Scene>(components_);
  Scene& next = *scene;
  engine_.SetScene(std::move(scene));
  EXPECT_THAT(physics_->world().motions(), IsEmpty());
  AddMovingBall(next, {100, 0, 0});
  ASSERT_EQ(engine_.Step(60), OkStatus());
  EXPECT_NEAR(DrawnX(), 101, 1e-3f);
}

TEST_F(SystemsTest, ReportsDrawingErrors) {
  draw_status_ = Status(StatusCode::kUnavailable, "GPU lost");
  EXPECT_EQ(engine_.Step(1),
            Status(StatusCode::kUnavailable, "renderer: GPU lost"));
}

// Counts how often an action is pressed.
class PressCounter : public System {
 public:
  explicit PressCounter(const Input& input) : input_(input) {}
  std::string_view name() const override { return "counter"; }
  Status FixedUpdate(Scene& /*scene*/) override {
    if (*input_.IsPressed("jump")) ++in_steps;
    return OkStatus();
  }
  Status Update(Scene& /*scene*/, float /*delta*/) override {
    if (*input_.IsPressed("jump")) ++in_frames;
    return OkStatus();
  }
  int in_steps = 0;
  int in_frames = 0;

 private:
  const Input& input_;
};

TEST(InputSystemTest, EachPressCountsOnceAtAnyFrameRate) {
  for (const int milliseconds : {3, 16, 50}) {
    const ComponentRegistry components;
    Logger logger;
    Engine engine(components, logger);
    Input input({.actions = {{"jump", {Button::kSpace}}}});
    engine.AddSystem(std::make_unique<InputSystem>(input));
    auto counter = std::make_unique<PressCounter>(input);
    const PressCounter& counts = *counter;
    engine.AddSystem(std::move(counter));
    for (int i = 0; i < 200; ++i) {
      if (i % 20 == 0) {
        ASSERT_EQ(input.Handle(ButtonEvent{Button::kSpace, true}), OkStatus());
      }
      if (i % 20 == 10) {
        ASSERT_EQ(input.Handle(ButtonEvent{Button::kSpace, false}), OkStatus());
      }
      ASSERT_EQ(engine.Tick(std::chrono::milliseconds(milliseconds)),
                OkStatus());
    }
    EXPECT_EQ(counts.in_steps, 10) << milliseconds;
    EXPECT_EQ(counts.in_frames, 10) << milliseconds;
  }
}

// ---- ScriptSystem ----------------------------------------------------------

// A ball falls on a floor and destroys itself. Returns where it was in each
// step, and what the script printed.
std::vector<std::string> DropBall() {
  ComponentRegistry components;
  RegisterPhysicsComponents(components);
  RegisterScriptComponent(components);
  Logger logger;
  const auto log = std::make_shared<MemoryLogSink>(1000);
  logger.AddSink(log);
  JobSystem jobs(2);
  constexpr std::string_view kBall = R"(
      local Ball = {}
      function Ball:on_start() self.steps = 0 end
      function Ball:on_fixed_update(dt)
        self.steps = self.steps + 1
        local position = self.entity.Transform.position
        print(self.steps, position, self.entity:id(), math.random())
      end
      function Ball:on_collision_enter(contact)
        print('hit', contact.other.name, contact.normal.y > 0.9)
        self.entity:destroy()
      end
      function Ball:on_destroy() print('gone') end
      return Ball)";
  ScriptRunner::Options options;
  options.logger = &logger;
  options.load_script = [&](const AssetRef& asset) {
    return StatusOr<ScriptRunner::Source>(
        {.path = asset.path, .text = std::string(kBall)});
  };
  ScriptRunner runner(std::move(options));
  Engine engine(components, logger);
  engine.AddSystem(std::make_unique<ScriptSystem>(runner));
  auto physics = std::make_unique<PhysicsSystem>(PhysicsWorld::Options{
      .logger = &logger, .jobs = &jobs, .load_asset = [](const AssetId&) {
        return StatusOr<std::string>(Status(StatusCode::kNotFound, "none"));
      }});
  const PhysicsSystem& world = *physics;
  engine.AddSystem(std::move(physics));
  engine.AddSystem(std::make_unique<ContactSystem>(runner, world));

  const Entity floor = engine.scene().Create("floor");
  engine.scene().Set(floor, BoxCollider{.size = Vec3(10, 1, 10)});
  const StatusOr<Entity> ball = engine.scene().CreateWithId(
      EntityId::Derive(EntityId(), EntityId()), "ball");
  EXPECT_EQ(ball.status(), OkStatus());
  engine.scene().Edit<Transform>(
      *ball, [](Transform& transform) { transform.position.y = 2; });
  engine.scene().Set(*ball, RigidBody{});
  engine.scene().Set(*ball, SphereCollider{});
  const AssetRef script{.id = AssetId::Random(), .path = "ball.lua"};
  engine.scene().Set(*ball, Script{{{.script = script}}});
  EXPECT_EQ(engine.Step(120), OkStatus());
  EXPECT_FALSE(engine.scene().IsAlive(*ball));

  std::vector<std::string> lines;
  for (const LogEntry& entry : log->Entries()) lines.push_back(entry.message);
  return lines;
}

TEST(ScriptSystemTest, RunsWithPhysicsTheSameEachTime) {
  const std::vector<std::string> lines = DropBall();
  ASSERT_GT(lines.size(), 10);
  EXPECT_EQ(lines[lines.size() - 2], "hit floor true");
  EXPECT_EQ(lines.back(), "gone");
  EXPECT_EQ(DropBall(), lines);
}

// ---- AudioSystem -----------------------------------------------------------

// A WAV file with 0.1 seconds of the same value.
std::string MakeSound() {
  constexpr size_t kSamples = 4800;
  std::string file("RIFF\xa4\x25\0\0WAVEfmt \x10\0\0\0\1\0\1\0", 24);
  file += std::string("\x80\xbb\0\0\0\x77\1\0\2\0\x10\0", 12);
  file += std::string("data\x80\x25\0\0", 8);
  for (size_t i = 0; i < kSamples; ++i) file += std::string("\0\x40", 2);
  return file;
}

TEST(AudioSystemTest, PlaysWhatTheCameraHears) {
  ComponentRegistry components;
  RegisterAudioComponents(components);
  RegisterRendererComponents(components);
  Logger logger;
  AudioMixer mixer({.logger = &logger,
                    .load_asset =
                        [](const AssetId&) {
                          return StatusOr<std::string>(EncodeOriginalFile(
                              AssetType::kAudio, MakeSound()));
                        },
                    .open_device = false});
  Engine engine(components, logger);
  auto system = std::make_unique<AudioSystem>(mixer);
  AudioSystem& audio = *system;
  engine.AddSystem(std::move(system));
  Scene& scene = engine.scene();
  const auto add_camera = [&](float x, int priority) {
    const Entity camera = scene.Create("camera");
    scene.Set(camera, Transform{.position = Vec3(x, 0, 0)});
    scene.Set(camera, Camera{.priority = priority});
    return camera;
  };
  // Left or right of the sound.
  const Entity left = add_camera(-5, 0);
  const Entity sound = scene.Create("sound");
  scene.Set(sound, AudioSource{.clip = {.id = AssetId::Random(), .path = "a"},
                               .loop = true,
                               .min_distance = 10,
                               .max_distance = 20});
  const auto is_right = [&] {
    EXPECT_EQ(engine.Step(1), OkStatus());
    std::vector<float> samples(size_t{4800} * 2);
    mixer.Render(samples);
    const float difference = samples.back() - samples[samples.size() - 2];
    EXPECT_GT(std::abs(difference), 0.1f);
    return difference > 0;
  };
  EXPECT_TRUE(is_right());
  add_camera(5, 0);
  EXPECT_TRUE(is_right());
  const Entity important = add_camera(5, 1);
  EXPECT_FALSE(is_right());
  scene.Destroy(important);
  EXPECT_TRUE(is_right());
  scene.Destroy(left);
  EXPECT_FALSE(is_right());

  EXPECT_TRUE(audio.world().IsPlaying(sound));
  scene.Edit<AudioSource>(sound, [](AudioSource& it) { it.loop = false; });
  EXPECT_EQ(engine.Step(10), OkStatus());
  EXPECT_FALSE(audio.world().IsPlaying(sound));
  audio.world().Play(sound);
  EXPECT_EQ(mixer.active_voices(), 1);
  engine.SetScene(std::make_unique<Scene>(components));
  EXPECT_EQ(mixer.active_voices(), 0);
}

// ---- InterpolateMotions ----------------------------------------------------

class InterpolateMotionsTest : public testing::Test {
 protected:
  // Where a point of `entity` is drawn.
  Vec3 Drawn(Entity entity, const Vec3& point, float interpolation) {
    const DrawOffsets offsets =
        InterpolateMotions(scene_, motions_, interpolation);
    const auto it = offsets.find(entity);
    const Vec4 place = scene_.WorldMatrix(entity) * Vec4(point, 1);
    return Vec3(it == offsets.end() ? place : it->second * place);
  }
  Entity AddMoved(const Trs& from, const Trs& to) {
    const Entity entity = scene_.Create("x");
    scene_.Set(entity,
               Transform{.position = to.position, .rotation = to.rotation});
    motions_.push_back({.entity = entity, .from = from, .to = to});
    return entity;
  }
  static void ExpectNear(const Vec3& actual, const Vec3& expected) {
    EXPECT_LT(glm::distance(actual, expected), 1e-4f)
        << actual.x << ", " << actual.y << ", " << actual.z;
  }

  ComponentRegistry components_;
  Scene scene_{components_};
  std::vector<BodyMotion> motions_;
};

TEST_F(InterpolateMotionsTest, BlendsPositionAndRotation) {
  const Entity entity = AddMoved(
      {.position = {10, 0, 0}},
      {.position = {12, 0, 0}, .rotation = QuatFromEulerDegrees({0, 0, 90})});
  ExpectNear(Drawn(entity, Vec3(0), 0), {10, 0, 0});
  ExpectNear(Drawn(entity, Vec3(0), 0.25f), {10.5f, 0, 0});
  ExpectNear(Drawn(entity, Vec3(0), 1), {12, 0, 0});
  ExpectNear(Drawn(entity, {1, 0, 0}, 0), {11, 0, 0});
  const float half = std::sqrt(0.5f);
  ExpectNear(Drawn(entity, {1, 0, 0}, 0.5f), {11 + half, half, 0});
  ExpectNear(Drawn(entity, {1, 0, 0}, 1), {12, 1, 0});
}

TEST_F(InterpolateMotionsTest, ShowsWhatTheGameChangedSince) {
  const Entity entity = AddMoved(
      {.position = {10, 0, 0}}, {.position = {10.2f, 0, 0},
                                 .rotation = QuatFromEulerDegrees({0, 0, 10})});
  // Far away, where turning around the old place would move it a lot.
  scene_.Edit<Transform>(entity,
                         [](Transform& t) { t.position = {1000, 0, 0}; });
  ExpectNear(Drawn(entity, Vec3(0), 0.5f), {999.9f, 0, 0});
  scene_.Edit<Transform>(entity, [](Transform& t) {
    t.position = {10.2f, 0, 0};
    t.rotation = QuatFromEulerDegrees({0, 0, 100});
  });
  // Moves on smoothly, and is turned.
  ExpectNear(Drawn(entity, Vec3(0), 0.5f), {10.1f, 0, 0});
  EXPECT_GT(Drawn(entity, {1, 0, 0}, 0.5f).y, 0.99f);
}

TEST_F(InterpolateMotionsTest, IgnoresDestroyedEntities) {
  scene_.Destroy(AddMoved({}, {.position = {1, 0, 0}}));
  EXPECT_THAT(InterpolateMotions(scene_, motions_, 0.5f), IsEmpty());
}

}  // namespace
}  // namespace moengine
