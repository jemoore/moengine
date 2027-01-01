#include "moengine/runtime/engine.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "moengine/scene/scene_file.h"

namespace moengine {
namespace {

using std::chrono::milliseconds;
using testing::ElementsAre;
using testing::FloatEq;

// Records its calls, or does what a test wants.
class TestSystem : public System {
 public:
  TestSystem(std::string name, std::vector<std::string>& calls)
      : name_(std::move(name)), calls_(calls) {}

  std::string_view name() const override { return name_; }
  void SceneChanged(Scene& scene) override {
    // The previous scene must still be there.
    if (scene_) previous_sizes.push_back(scene_->size());
    scene_ = &scene;
  }
  Status FixedUpdate(Scene& scene) override {
    calls_.push_back(name_ + " fixed");
    return on_fixed_update ? on_fixed_update(scene) : OkStatus();
  }
  Status Update(Scene& scene, const FrameTime& time) override {
    calls_.push_back(name_ + " update");
    deltas.push_back(time.delta);
    real_deltas.push_back(time.real_delta);
    return on_update ? on_update(scene) : OkStatus();
  }
  Status Present(const Scene& scene, float interpolation) override {
    calls_.push_back(name_ + " present");
    interpolations.push_back(interpolation);
    entities_presented = scene.size();
    return OkStatus();
  }

  std::function<Status(Scene&)> on_fixed_update;
  std::function<Status(Scene&)> on_update;
  std::vector<float> deltas;
  std::vector<float> real_deltas;
  std::vector<float> interpolations;
  size_t entities_presented = 0;
  std::vector<size_t> previous_sizes;

 private:
  Scene* scene_ = nullptr;
  std::string name_;
  std::vector<std::string>& calls_;
};

class CountingSink : public LogSink {
 public:
  void Write(const LogEntry& /*entry*/) override { ++count; }
  int count = 0;
};

class EngineTest : public testing::Test {
 protected:
  EngineTest() { logger_.AddSink(sink_); }

  TestSystem& Add(const std::string& name) {
    auto system = std::make_unique<TestSystem>(name, calls_);
    TestSystem& result = *system;
    engine_.AddSystem(std::move(system));
    return result;
  }

  ComponentRegistry components_;
  Logger logger_;
  std::shared_ptr<CountingSink> sink_ = std::make_shared<CountingSink>();
  std::vector<std::string> calls_;
  Engine engine_{components_, logger_};
};

TEST_F(EngineTest, RunsPhasesAndSystemsInOrder) {
  Add("a");
  Add("b");
  ASSERT_EQ(engine_.Tick(milliseconds(34)), OkStatus());
  EXPECT_THAT(calls_,
              ElementsAre("a fixed", "b fixed", "a fixed", "b fixed",
                          "a update", "b update", "a present", "b present"));
  EXPECT_EQ(engine_.fixed_steps(), 2);
  EXPECT_EQ(engine_.frames(), 1);
}

TEST_F(EngineTest, DrawsFramesWithoutAFixedStep) {
  const TestSystem& system = Add("a");
  ASSERT_EQ(engine_.Tick(milliseconds(5)), OkStatus());
  EXPECT_THAT(calls_, ElementsAre("a update", "a present"));
  EXPECT_THAT(system.deltas, ElementsAre(FloatEq(0.005f)));
  EXPECT_THAT(system.interpolations, ElementsAre(FloatEq(0.3f)));
}

TEST_F(EngineTest, DrawsTheLastFrameAgain) {
  const TestSystem& system = Add("a");
  ASSERT_EQ(engine_.Redraw(), OkStatus());
  EXPECT_THAT(calls_, testing::IsEmpty());
  ASSERT_EQ(engine_.Tick(milliseconds(5)), OkStatus());
  calls_.clear();
  ASSERT_EQ(engine_.Redraw(), OkStatus());
  EXPECT_THAT(calls_, ElementsAre("a present"));
  EXPECT_THAT(system.interpolations, ElementsAre(FloatEq(0.3f), FloatEq(0.3f)));
  EXPECT_EQ(engine_.frames(), 1);
}

TEST_F(EngineTest, StepsOncePerFrame) {
  const TestSystem& system = Add("a");
  ASSERT_EQ(engine_.Tick(milliseconds(10)), OkStatus());
  calls_.clear();
  ASSERT_EQ(engine_.Step(2), OkStatus());
  EXPECT_THAT(calls_, ElementsAre("a fixed", "a update", "a present", "a fixed",
                                  "a update", "a present"));
  EXPECT_EQ(system.deltas.back(), kFixedDelta);
  EXPECT_EQ(system.interpolations.back(), 1);
  ASSERT_EQ(engine_.Step(0), OkStatus());
  EXPECT_EQ(engine_.fixed_steps(), 2);
}

TEST_F(EngineTest, TimeCanBeScaled) {
  TestSystem& system = Add("a");
  std::vector<double> fixed;
  std::vector<double> frames;
  system.on_fixed_update = [&](Scene&) {
    fixed.push_back(engine_.time().now * 60);
    EXPECT_EQ(engine_.time().delta, kFixedDelta);
    return OkStatus();
  };
  system.on_update = [&](Scene&) {
    frames.push_back(engine_.time().now * 60);
    EXPECT_EQ(engine_.time().delta, system.deltas.back());
    EXPECT_EQ(engine_.time().frame, engine_.frames());
    return OkStatus();
  };
  ASSERT_EQ(engine_.Step(1), OkStatus());
  engine_.SetTimeScale(0.5);
  ASSERT_EQ(engine_.Step(2), OkStatus());
  engine_.SetTimeScale(0);
  ASSERT_EQ(engine_.Step(1), OkStatus());
  ASSERT_EQ(engine_.Tick(milliseconds(50)), OkStatus());
  engine_.SetTimeScale(2);
  ASSERT_EQ(engine_.Step(1), OkStatus());
  EXPECT_THAT(fixed, ElementsAre(1, 2, 3, 4));
  EXPECT_THAT(frames, ElementsAre(1, 1.5, 2, 2, 2, 4));
  EXPECT_THAT(system.deltas,
              ElementsAre(kFixedDelta, kFixedDelta / 2, kFixedDelta / 2, 0, 0,
                          kFixedDelta * 2));
  EXPECT_EQ(system.real_deltas[3], kFixedDelta);
  EXPECT_FLOAT_EQ(system.real_deltas[4], 0.05f);

  engine_.SetTimeScale(1000);
  EXPECT_EQ(engine_.time_scale(), kMaxTimeScale);
  engine_.SetTimeScale(-1);
  EXPECT_EQ(engine_.time_scale(), 0);
  engine_.SetTimeScale(std::nan(""));
  EXPECT_EQ(engine_.time_scale(), 0);
}

TEST_F(EngineTest, LimitsWorkAndReportsLostTimeRarely) {
  const TestSystem& system = Add("a");
  for (int i = 0; i < 60; ++i) {
    ASSERT_EQ(engine_.Tick(std::chrono::seconds(1)), OkStatus());
  }
  EXPECT_EQ(engine_.fixed_steps(), 60 * kMaxStepsPerTick);
  EXPECT_FLOAT_EQ(system.deltas[0], kMaxStepsPerTick * kFixedDelta);
  EXPECT_EQ(sink_->count, 1);
  ASSERT_EQ(engine_.Tick(Duration(0)), OkStatus());
  EXPECT_EQ(sink_->count, 2);
  for (int i = 0; i < 100; ++i) {
    ASSERT_EQ(engine_.Tick(milliseconds(16)), OkStatus());
  }
  EXPECT_EQ(sink_->count, 2);
}

TEST_F(EngineTest, DestroysQueuedEntitiesAfterEachPhase) {
  TestSystem& a = Add("a");
  TestSystem& b = Add("b");
  Entity entity = engine_.scene().Create("x");
  a.on_fixed_update = [&](Scene& scene) {
    scene.QueueDestroy(entity);
    return OkStatus();
  };
  b.on_fixed_update = [&](Scene& scene) {
    // Later systems still see it in the same step.
    EXPECT_TRUE(scene.IsAlive(entity));
    return OkStatus();
  };
  b.on_update = [&](Scene& scene) {
    EXPECT_FALSE(scene.IsAlive(entity));
    entity = scene.Create("y");
    scene.QueueDestroy(entity);
    return OkStatus();
  };
  ASSERT_EQ(engine_.Step(1), OkStatus());
  EXPECT_EQ(a.entities_presented, 0);
}

TEST_F(EngineTest, StopsAtAnError) {
  TestSystem& a = Add("a");
  Add("b");
  a.on_update = [](Scene&) {
    return Status(StatusCode::kUnavailable, "GPU lost");
  };
  const Status status = engine_.Step(3);
  EXPECT_EQ(status, Status(StatusCode::kUnavailable, "a: GPU lost"));
  EXPECT_THAT(calls_, ElementsAre("a fixed", "b fixed", "a update"));
  // It can go on afterwards.
  a.on_update = nullptr;
  EXPECT_EQ(engine_.Step(1), OkStatus());
}

TEST_F(EngineTest, ReplacesTheScene) {
  engine_.scene().Create("old");
  const TestSystem& early = Add("early");
  auto scene = std::make_unique<Scene>(components_);
  scene->Create("new");
  scene->Create("new");
  engine_.SetScene(std::move(scene));
  const TestSystem& system = Add("a");
  ASSERT_EQ(engine_.Step(1), OkStatus());
  EXPECT_EQ(system.entities_presented, 2);
  EXPECT_THAT(early.previous_sizes, ElementsAre(1));
  EXPECT_THAT(system.previous_sizes, testing::IsEmpty());
}

// Moves, creates and destroys entities in a way that depends on chance and on
// everything that happened before.
class ChaoticSystem : public System {
 public:
  std::string_view name() const override { return "chaos"; }

  Status FixedUpdate(Scene& scene) override {
    const std::vector<Entity> entities = scene.InOrder();
    std::array<uint8_t, 16> id = {1};
    for (size_t i = 0; i < 4; ++i) {
      id[12 + i] = static_cast<uint8_t>(count_ >> (8 * i));
    }
    ++count_;
    const Entity parent = entities.empty() || random_() % 3 == 0
                              ? kNullEntity
                              : entities[random_() % entities.size()];
    MO_RETURN_IF_ERROR(
        scene.CreateWithId(EntityId(Uuid(id)), "x", parent).status());
    for (const Entity entity : entities) {
      scene.Edit<Transform>(entity, [&](Transform& transform) {
        const Vec3 world(scene.WorldMatrix(entity)[3]);
        transform.position += Vec3(0.1f, 0.01f * world.x, 0) * kFixedDelta;
      });
    }
    if (entities.size() > 20) {
      scene.QueueDestroy(entities[random_() % entities.size()]);
    }
    return OkStatus();
  }

 private:
  std::mt19937 random_{7};
  uint32_t count_ = 0;
};

TEST_F(EngineTest, RepeatsExactly) {
  const auto run = [&](const std::function<void(Engine&)>& advance) {
    Engine engine(components_, logger_);
    engine.AddSystem(std::make_unique<ChaoticSystem>());
    advance(engine);
    EXPECT_EQ(engine.fixed_steps(), 600);
    return *WriteScene(engine.scene());
  };
  const std::string stepped =
      run([](Engine& engine) { ASSERT_EQ(engine.Step(600), OkStatus()); });
  EXPECT_EQ(run([](Engine& engine) {
              for (int i = 0; i < 600; ++i) {
                ASSERT_EQ(engine.Step(1), OkStatus());
              }
            }),
            stepped);
  // The frame rate does not matter for what happens in fixed steps.
  EXPECT_EQ(run([](Engine& engine) {
              std::mt19937 random(3);
              while (engine.fixed_steps() < 600) {
                ASSERT_EQ(
                    engine.Tick(std::chrono::microseconds(random() % 16'000)),
                    OkStatus());
              }
            }),
            stepped);
}

TEST_F(EngineTest, MeasuresEachSystem) {
  EXPECT_TRUE(engine_.system_times().empty());
  TestSystem& slow = Add("slow");
  Add("fast");
  const auto wait = [](Scene&) {
    const auto begin = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - begin < milliseconds(2)) {
    }
    return OkStatus();
  };
  slow.on_fixed_update = wait;
  slow.on_update = wait;
  ASSERT_EQ(engine_.Step(1), OkStatus());
  ASSERT_EQ(engine_.system_times().size(), 2);
  EXPECT_EQ(engine_.system_times()[0].name, "slow");
  EXPECT_EQ(engine_.system_times()[1].name, "fast");
  // Everything that it did in the frame.
  EXPECT_GE(engine_.system_times()[0].time, milliseconds(4));
  // Of one frame only, and without the time of others.
  slow.on_fixed_update = nullptr;
  slow.on_update = nullptr;
  const std::chrono::nanoseconds before = engine_.system_times()[0].time;
  ASSERT_EQ(engine_.Step(1), OkStatus());
  EXPECT_LT(engine_.system_times()[0].time, before);
  // A frame that failed does not count.
  slow.on_update = [](Scene&) { return Status(StatusCode::kInternal, "x"); };
  const std::chrono::nanoseconds complete = engine_.system_times()[0].time;
  EXPECT_FALSE(engine_.Step(1).ok());
  EXPECT_EQ(engine_.system_times()[0].time, complete);
}

using EngineDeathTest = EngineTest;

TEST_F(EngineDeathTest, CatchesMisuse) {
  EXPECT_DEATH(engine_.SetScene(nullptr), "no scene");
  TestSystem& system = Add("a");
  system.on_update = [&](Scene&) { return engine_.Step(1); };
  EXPECT_DEATH(static_cast<void>(engine_.Step(1)), "while a system runs");
}

}  // namespace
}  // namespace moengine
