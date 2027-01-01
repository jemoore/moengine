#include "moengine/physics/physics_world.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "moengine/assets/mesh.h"
#include "moengine/physics/components.h"
#include "physics_test.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

constexpr float kInfinity = std::numeric_limits<float>::infinity();
constexpr float kNan = std::numeric_limits<float>::quiet_NaN();

// ---- Movement --------------------------------------------------------------

TEST_F(PhysicsWorldTest, FallsAsFastAsItShould) {
  const Entity ball =
      AddBody({1, 100, 2}, SphereCollider(), {.linear_damping = 0});
  const Entity half = AddBody({10, 100, 0}, SphereCollider(),
                              {.linear_damping = 0, .gravity_scale = 0.5f});
  const Entity heavy = AddBody({20, 100, 0}, SphereCollider(),
                               {.mass = 1000, .linear_damping = 0});
  Step(60);
  // The sum over the steps of v * dt, with v = 10 * n * dt.
  const float fallen = 10 * kDelta * kDelta * (60 * 61 / 2.0f);
  EXPECT_NEAR(PositionOf(ball).y, 100 - fallen, 1e-3f);
  EXPECT_FLOAT_EQ(PositionOf(ball).x, 1);
  EXPECT_NEAR(VelocityOf(ball).y, -10, 1e-4f);
  EXPECT_NEAR(PositionOf(half).y, 100 - fallen / 2, 1e-3f);
  EXPECT_NEAR(PositionOf(heavy).y, 100 - fallen, 1e-3f);
}

TEST_F(PhysicsWorldTest, TellsHowBodiesMoved) {
  AddFloor();
  const Entity ball = AddBody({0, 5, 0}, SphereCollider(),
                              {.lock_rotation = {true, true, true}});
  const Entity parent = Add({0, 10, 0});
  const Entity lift = Add({5, 0, 0}, parent);
  scene_.Set(lift, BoxCollider());
  scene_.Set(lift, RigidBody{.type = BodyType::kKinematic});
  const Entity person = Add({9, 5, 0});
  scene_.Set(person, CharacterController());
  EXPECT_THAT(world().motions(), IsEmpty());
  Step(5);

  const Vec3 ball_before = PositionOf(ball);
  Move(parent, {0, 11, 0});
  ASSERT_EQ(world().MoveCharacter(person, {0, 0, 6}), OkStatus());
  Step(1);
  std::map<Entity, BodyMotion> motions;
  for (const BodyMotion& motion : world().motions()) {
    motions.emplace(motion.entity, motion);
  }
  ASSERT_THAT(world().motions(), SizeIs(3));
  EXPECT_EQ(motions[ball].from.position, ball_before);
  EXPECT_EQ(motions[ball].to.position, PositionOf(ball));
  EXPECT_EQ(motions[lift].from.position, Vec3(5, 10, 0));
  EXPECT_EQ(motions[lift].to.position, Vec3(5, 11, 0));
  EXPECT_EQ(motions[person].from.position, Vec3(9, 5, 0));
  EXPECT_EQ(motions[person].to.position, PositionOf(person));

  // The way to where the game puts something is not a movement.
  Move(ball, {50, 5, 0});
  Move(person, {60, 5, 0});
  ASSERT_EQ(world().MoveCharacter(person, {0, 0, 6}), OkStatus());
  Step(1);
  ASSERT_THAT(world().motions(), SizeIs(2));
  for (const BodyMotion& motion : world().motions()) {
    EXPECT_LT(glm::distance(motion.from.position, motion.to.position), 0.2f);
  }

  Step(300);
  EXPECT_THAT(world().motions(), IsEmpty());  // Everything rests.
}

TEST_F(PhysicsWorldTest, DampingSlowsDown) {
  gravity_ = Vec3(0);
  const Entity ball =
      AddBody({0, 0, 0}, SphereCollider(), {.linear_damping = 1});
  ASSERT_EQ(world().SetVelocity(ball, {8, 0, 0}), OkStatus());
  Step(60);
  EXPECT_NEAR(VelocityOf(ball).x, 8 * std::pow(1 - kDelta, 60), 1e-3f);
}

TEST_F(PhysicsWorldTest, ComesToRestOnTheFloor) {
  AddFloor();
  const Entity box = AddBody({0, 2, 0}, BoxCollider());
  const Entity ball = AddBody({5, 2, 0}, SphereCollider{.radius = 0.3f});
  const Entity capsule = AddBody({-5, 2, 0}, CapsuleCollider(),
                                 {.lock_rotation = {true, true, true}});
  Step(240);
  EXPECT_NEAR(PositionOf(box).y, 0.5f, 0.03f);
  EXPECT_NEAR(PositionOf(ball).y, 0.3f, 0.03f);
  EXPECT_NEAR(PositionOf(capsule).y, 1, 0.03f);
  EXPECT_TRUE(*world().IsAsleep(box));
  EXPECT_THAT(Messages(), IsEmpty());
}

TEST_F(PhysicsWorldTest, FrictionStopsAsItShould) {
  AddFloor(0.25f);
  const Entity box =
      AddBody({0, 0.5f, 0}, BoxCollider{.friction = 1},
              {.linear_damping = 0, .lock_rotation = {true, true, true}});
  ASSERT_EQ(world().SetVelocity(box, {5, 0, 0}), OkStatus());
  Step(180);
  // The square root of 0.25 * 1 slows by 5 m/s^2, so it stops after 1 s.
  EXPECT_NEAR(PositionOf(box).x, 2.5f, 0.15f);
}

TEST_F(PhysicsWorldTest, BouncesAsHighAsItShould) {
  AddFloor();
  const Entity ball = AddBody({0, 5.5f, 0}, SphereCollider{.restitution = 0.8f},
                              {.linear_damping = 0});
  ASSERT_GT(StepUntil(200, [&] { return VelocityOf(ball).y > 0; }), 0);
  float highest = 0;
  Step(1);
  while (VelocityOf(ball).y > 0) {
    highest = std::max(highest, PositionOf(ball).y);
    Step(1);
  }
  // Fell 5 m; keeps 0.8 of the speed and therefore 0.64 of the height.
  EXPECT_NEAR(highest, 0.5f + 5 * 0.64f, 0.25f);
}

TEST_F(PhysicsWorldTest, LockedAxesDoNotMove) {
  const Entity box = AddBody(
      {0, 0, 0}, BoxCollider(),
      {.lock_position = {.y = true, .z = true}, .lock_rotation = {.x = true}});
  ASSERT_EQ(world().AddImpulse(box, {1, 1, 1}, Vec3(0.3f, 0.2f, 0.1f)),
            OkStatus());
  Step(30);
  EXPECT_GT(PositionOf(box).x, 0.1f);
  EXPECT_NEAR(PositionOf(box).y, 0, 1e-5f);
  EXPECT_NEAR(PositionOf(box).z, 0, 1e-5f);
  EXPECT_NEAR(world().AngularVelocity(box)->x, 0, 1e-5f);
  EXPECT_NE(world().AngularVelocity(box)->y, 0);
}

TEST_F(PhysicsWorldTest, StaysIfAllAxesAreLocked) {
  const Entity box = AddBody({0, 5, 0}, BoxCollider(),
                             {.lock_position = {true, true, true},
                              .lock_rotation = {true, true, true}});
  Step(10);
  EXPECT_EQ(PositionOf(box), Vec3(0, 5, 0));
  EXPECT_FALSE(world().SetVelocity(box, {1, 0, 0}).ok());
}

TEST_F(PhysicsWorldTest, ContinuousBodiesDoNotPassThroughWalls) {
  gravity_ = Vec3(0);
  const Entity wall = Add({10, 0, 0});
  scene_.Set(wall, BoxCollider{.size = {0.05f, 10, 10}});
  const RigidBody fast = {.continuous = true};
  const Entity bullet =
      AddBody({0, 0, 0}, SphereCollider{.radius = 0.05f}, fast);
  const Entity ghost =
      AddBody({0, 2, 0}, SphereCollider{.radius = 0.05f}, RigidBody());
  ASSERT_EQ(world().SetVelocity(bullet, {400, 0, 0}), OkStatus());
  ASSERT_EQ(world().SetVelocity(ghost, {400, 0, 0}), OkStatus());
  Step(10);
  EXPECT_LT(PositionOf(bullet).x, 10);
  EXPECT_GT(PositionOf(ghost).x, 10);  // Otherwise the test shows nothing.
}

TEST_F(PhysicsWorldTest, FallsWithoutACollider) {
  const Entity entity = Add({0, 10, 0});
  scene_.Set(entity, RigidBody());
  Step(30);
  EXPECT_LT(PositionOf(entity).y, 9);
}

// ---- Forces ----------------------------------------------------------------

TEST_F(PhysicsWorldTest, ForcesAccelerateByMass) {
  gravity_ = Vec3(0);
  const Entity box =
      AddBody({0, 0, 0}, BoxCollider(), {.mass = 4, .linear_damping = 0});
  for (int i = 0; i < 60; ++i) {
    ASSERT_EQ(world().AddForce(box, {8, 0, 0}), OkStatus());
    Step(1);
  }
  EXPECT_NEAR(VelocityOf(box).x, 2, 1e-3f);
  Step(1);  // A force acts for one step only.
  EXPECT_NEAR(VelocityOf(box).x, 2, 1e-3f);
  ASSERT_EQ(world().AddImpulse(box, {0, 8, 0}), OkStatus());
  EXPECT_NEAR(VelocityOf(box).y, 2, 1e-3f);
}

TEST_F(PhysicsWorldTest, TorqueTurnsByInertia) {
  gravity_ = Vec3(0);
  const Entity box = AddBody({0, 0, 0}, BoxCollider{.size = {1, 2, 3}},
                             {.mass = 12, .angular_damping = 0});
  // Around Y: mass / 12 * (1 * 1 + 3 * 3) = 10.
  for (int i = 0; i < 60; ++i) {
    ASSERT_EQ(world().AddTorque(box, {0, 5, 0}), OkStatus());
    Step(1);
  }
  EXPECT_NEAR(world().AngularVelocity(box)->y, 0.5f, 0.01f);

  // The same with a force at a point: 1.5 m away, so the torque is r x F.
  ASSERT_EQ(world().SetAngularVelocity(box, Vec3(0)), OkStatus());
  const Mat4 pose = scene_.WorldMatrix(box);
  const auto world_from_box = [&](const Vec3& v) {
    return Vec3(pose * Vec4(v, 0));
  };
  ASSERT_EQ(world().AddImpulse(box, world_from_box({2, 0, 0}),
                               PositionOf(box) + world_from_box({0, 0, 1.5f})),
            OkStatus());
  EXPECT_NEAR(world().AngularVelocity(box)->y, 0.3f, 0.01f);
}

TEST_F(PhysicsWorldTest, OnlyDynamicBodiesCanBePushed) {
  const Entity floor = AddFloor();
  const Entity lift =
      AddBody({0, 5, 0}, BoxCollider(), {.type = BodyType::kKinematic});
  const Entity plain = Add({0, 0, 0});
  for (const Entity entity : {floor, lift, plain}) {
    EXPECT_EQ(world().AddForce(entity, {1, 0, 0}).code(),
              StatusCode::kFailedPrecondition);
    EXPECT_FALSE(world().Velocity(entity).ok());
  }
  const Entity gone = Add({0, 0, 0});
  scene_.Destroy(gone);
  EXPECT_EQ(world().Wake(gone).code(), StatusCode::kNotFound);
  EXPECT_FALSE(world().AddForce(kNullEntity, {1, 0, 0}).ok());
}

TEST_F(PhysicsWorldTest, RefusesNumbersThatAreNotFinite) {
  const Entity box = AddBody({0, 0, 0}, BoxCollider());
  const Vec3 bad(0, kNan, 0);
  const Vec3 worse(kInfinity, 0, 0);
  EXPECT_FALSE(world().SetVelocity(box, bad).ok());
  EXPECT_FALSE(world().SetAngularVelocity(box, worse).ok());
  EXPECT_FALSE(world().AddForce(box, bad).ok());
  EXPECT_FALSE(world().AddForce(box, Vec3(1), worse).ok());
  EXPECT_FALSE(world().AddImpulse(box, worse).ok());
  EXPECT_FALSE(world().AddImpulse(box, Vec3(1), bad).ok());
  EXPECT_FALSE(world().AddTorque(box, bad).ok());
  world().SetGravity(bad);
  EXPECT_EQ(world().gravity(), Vec3(0, -10, 0));
}

TEST_F(PhysicsWorldTest, SurvivesHugeForces) {
  const Entity box = AddBody({0, 0, 0}, BoxCollider());
  constexpr float kHuge = std::numeric_limits<float>::max();
  for (int i = 0; i < 5; ++i) {
    ASSERT_EQ(world().AddForce(box, Vec3(kHuge), Vec3(1, 2, 3)), OkStatus());
    ASSERT_EQ(world().AddImpulse(box, Vec3(-kHuge), Vec3(3, 2, 1)), OkStatus());
    ASSERT_EQ(world().AddTorque(box, Vec3(kHuge)), OkStatus());
    Step(1);
    const Transform& transform = *scene_.TryGet<Transform>(box);
    ASSERT_TRUE(std::isfinite(glm::length(transform.position)));
    ASSERT_NEAR(glm::length(transform.rotation), 1, 1e-3f);
  }
}

// ---- Following the scene ---------------------------------------------------

TEST_F(PhysicsWorldTest, TeleportsWhenTheGameMovesABody) {
  AddFloor();
  const Entity box = AddBody({0, 0.5f, 0}, BoxCollider());
  Step(120);
  ASSERT_TRUE(*world().IsAsleep(box));
  Move(box, {0, 3, 0});
  Step(1);
  EXPECT_FALSE(*world().IsAsleep(box));
  EXPECT_NEAR(PositionOf(box).y, 3, 0.01f);
  Step(120);
  EXPECT_NEAR(PositionOf(box).y, 0.5f, 0.03f);
}

TEST_F(PhysicsWorldTest, NoticesRemovedFloor) {
  const Entity floor = AddFloor();
  const Entity box = AddBody({0, 0.5f, 0}, BoxCollider());
  Step(120);
  ASSERT_TRUE(*world().IsAsleep(box));
  scene_.Destroy(floor);
  Step(30);
  EXPECT_LT(PositionOf(box).y, 0);
}

TEST_F(PhysicsWorldTest, NoticesFloorThatMovesAway) {
  const Entity floor = AddFloor();
  const Entity box = AddBody({0, 0.5f, 0}, BoxCollider());
  Step(120);
  ASSERT_TRUE(*world().IsAsleep(box));
  Move(floor, {0, -10, 0});
  Step(30);
  EXPECT_LT(PositionOf(box).y, 0);
}

TEST_F(PhysicsWorldTest, NoticesFloorThatShrinks) {
  const Entity floor = AddFloor();
  const Entity box = AddBody({20, 0.5f, 0}, BoxCollider());
  Step(120);
  ASSERT_TRUE(*world().IsAsleep(box));
  scene_.Edit<BoxCollider>(floor, [](BoxCollider& b) { b.size = Vec3(1); });
  Step(30);
  EXPECT_LT(PositionOf(box).y, 0);
}

TEST_F(PhysicsWorldTest, KinematicBodiesPushOthers) {
  gravity_ = Vec3(0);
  const Entity pusher =
      AddBody({0, 0, 0}, BoxCollider(), {.type = BodyType::kKinematic});
  const Entity box =
      AddBody({1.5f, 0, 0}, BoxCollider(), {.linear_damping = 0});
  for (int i = 1; i <= 60; ++i) {
    Move(pusher, {static_cast<float>(i) * kDelta * 2, 0, 0});  // 2 m/s
    Step(1);
  }
  EXPECT_FLOAT_EQ(PositionOf(pusher).x, 2);
  EXPECT_GT(PositionOf(box).x, 2.9f);
  EXPECT_NEAR(VelocityOf(box).x, 2, 0.05f);
  // It stops at once when the game no longer moves it.
  Step(30);
  EXPECT_FLOAT_EQ(PositionOf(pusher).x, 2);
  ASSERT_EQ(world().SetVelocity(box, Vec3(0)), OkStatus());
  Move(box, {3.1f, 0, 0});
  Step(30);
  EXPECT_NEAR(PositionOf(box).x, 3.1f, 1e-3f);
}

TEST_F(PhysicsWorldTest, SettingsCanChangeAtAnyTime) {
  const Entity box = AddBody({0, 0, 0}, BoxCollider(), {.linear_damping = 0});
  Step(30);
  const float speed = VelocityOf(box).y;
  scene_.Edit<RigidBody>(box, [](RigidBody& b) { b.gravity_scale = 0; });
  Step(30);
  EXPECT_NEAR(VelocityOf(box).y, speed, 1e-4f);
  // Needs a new body, which keeps the velocity.
  scene_.Edit<RigidBody>(box, [](RigidBody& b) { b.mass = 5; });
  Step(1);
  EXPECT_NEAR(VelocityOf(box).y, speed, 1e-4f);
  scene_.Edit<RigidBody>(box, [](RigidBody& b) { b.type = BodyType::kStatic; });
  const Vec3 before = PositionOf(box);
  Step(30);
  EXPECT_EQ(PositionOf(box), before);
  scene_.Remove<RigidBody>(box);
  scene_.Remove<BoxCollider>(box);
  Step(1);
  EXPECT_FALSE(world().Raycast(before + Vec3(0, 5, 0), {0, -1, 0}, 10));
}

TEST_F(PhysicsWorldTest, CollidersOfChildrenBelongToTheBody) {
  AddFloor();
  // A table: the legs are a child that is itself turned and scaled.
  const Entity table =
      AddBody({0, 3, 0}, BoxCollider{.size = {2, 0.1f, 2}}, {.mass = 5});
  const Entity middle = Add({0, -0.5f, 0}, table);
  scene_.Edit<Transform>(middle, [](Transform& t) {
    t.rotation = QuatFromEulerDegrees({0, 90, 0});
    t.scale = Vec3(2);
  });
  const Entity leg = Add({0, 0, 0}, middle);
  scene_.Set(leg, BoxCollider{.size = {0.5f, 0.5f, 0.75f}});
  Step(240);
  EXPECT_NEAR(PositionOf(table).y, 1, 0.03f);
  const auto hit =
      world().Raycast(PositionOf(table) + Vec3(5, -0.5f, 0), {-1, 0, 0}, 10);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->collider, leg);
  EXPECT_EQ(hit->body, table);
  EXPECT_NEAR(hit->point.x, 0.75f, 0.02f);  // 0.75 * 2 / 2, turned to X.
}

TEST_F(PhysicsWorldTest, ScaleAppliesToShapes) {
  const Entity box = Add({0, 0, 0});
  scene_.Set(box, BoxCollider{.size = {1, 2, 1}, .offset = {0, 1, 0}});
  Scale(box, {2, -3, 4});  // From 0 to -6.
  const Entity ball = Add({20, 0, 0});
  scene_.Set(ball, SphereCollider{.radius = 1});
  Scale(ball, {1, 3, 2});
  const Entity capsule = Add({40, 0, 0});
  scene_.Set(capsule, CapsuleCollider{.radius = 0.5f, .height = 4});
  Scale(capsule, {2, 0.75f, 1});  // Radius 1, height 3.
  const auto top = [&](float x) {
    return world().Raycast({x, 50, 0}, {0, -1, 0}, 100)->point.y;
  };
  const auto bottom = [&](float x) {
    return world().Raycast({x, -50, 0}, {0, 1, 0}, 100)->point.y;
  };
  EXPECT_NEAR(top(0), 0, 1e-3f);
  EXPECT_NEAR(bottom(0), -6, 1e-3f);
  EXPECT_NEAR(top(20), 3, 1e-3f);
  EXPECT_NEAR(top(40), 1.5f, 1e-3f);
  EXPECT_NEAR(world().Raycast({40, 0, 50}, {0, 0, -1}, 100)->point.z, 1, 1e-3f);
}

TEST_F(PhysicsWorldTest, ScaleOfTheBodyAppliesToChildren) {
  const Entity body = Add({0, 0, 0});
  scene_.Set(body, RigidBody{.type = BodyType::kStatic});
  Scale(body, {2, 3, 1});
  const Entity child = Add({5, 0, 0}, body);
  scene_.Set(child, BoxCollider());
  const auto hit = world().Raycast({10, 50, 0}, {0, -1, 0}, 100);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->collider, child);
  EXPECT_NEAR(hit->point.y, 1.5f, 1e-3f);
  EXPECT_FALSE(world().Raycast({5, 50, 0}, {0, -1, 0}, 100));
}

TEST_F(PhysicsWorldTest, TriggersDoNotChangeTheBalance) {
  gravity_ = Vec3(0);
  const Entity box = AddBody({0, 0, 0}, BoxCollider(), {.mass = 6});
  scene_.Set(box, SphereCollider{
                      .radius = 5, .offset = {4, 0, 0}, .is_trigger = true});
  ASSERT_EQ(world().AddImpulse(box, {0, 0, 6}, Vec3(0)), OkStatus());
  EXPECT_NEAR(VelocityOf(box).z, 1, 1e-3f);
  EXPECT_NEAR(glm::length(*world().AngularVelocity(box)), 0, 0.02f);
  // Inertia of the box alone: 6 / 6 * 1 * 1 = 1.
  ASSERT_EQ(world().AddImpulse(box, {0, 0, -1}, Vec3(0.5f, 0, 0)), OkStatus());
  EXPECT_NEAR(world().AngularVelocity(box)->y, 0.5f, 0.02f);
}

// ---- Meshes ----------------------------------------------------------------

TEST_F(PhysicsWorldTest, MeshesCollide) {
  const AssetRef cube{AssetId::Random()};
  files_[cube.id] = CubeFile(2);
  const Entity ground = Add({0, -4, 0});
  scene_.Set(ground, MeshCollider{.mesh = cube});
  Scale(ground, {10, 4, 10});  // The top is at height 0.
  const Entity rock =
      AddBody({0, 3, 0}, MeshCollider{.mesh = cube, .convex = true});
  Step(240);
  EXPECT_NEAR(PositionOf(rock).y, 1, 0.05f);
  EXPECT_THAT(Messages(), IsEmpty());

  // The same mesh without its scale, for another entity, is not loaded again.
  const int loads = loads_;
  const Entity other = Add({100, 0, 0});
  scene_.Set(other, MeshCollider{.mesh = cube});
  EXPECT_NEAR(world().Raycast({100, 5, 0}, {0, -1, 0}, 10)->point.y, 1, 1e-3f);
  EXPECT_EQ(loads_, loads);

  files_[cube.id] = CubeFile(4);
  world().ReloadMeshes(std::vector{cube.id});
  EXPECT_NEAR(world().Raycast({100, 5, 0}, {0, -1, 0}, 10)->point.y, 2, 1e-3f);
}

TEST_F(PhysicsWorldTest, DynamicMeshesBecomeConvex) {
  AddFloor();
  const AssetRef cube{AssetId::Random()};
  files_[cube.id] = CubeFile(1);
  const Entity rock = AddBody({0, 1, 0}, MeshCollider{.mesh = cube});
  const Entity on_top = AddBody({0, 2.5f, 0}, MeshCollider{.mesh = cube});
  Step(180);
  EXPECT_NEAR(PositionOf(rock).y, 0.5f, 0.03f);
  EXPECT_NEAR(PositionOf(on_top).y, 1.5f, 0.05f);
  EXPECT_THAT(Messages(), HasSubstr("must be convex"));
}

TEST_F(PhysicsWorldTest, KinematicMeshesPush) {
  gravity_ = Vec3(0);
  const AssetRef cube{AssetId::Random()};
  files_[cube.id] = CubeFile(1);
  const Entity wall = Add({0, 0, 0});  // Touches the mesh all the time.
  scene_.Set(wall, MeshCollider{.mesh = cube});
  const Entity pusher = AddBody({0.2f, 0, 0}, MeshCollider{.mesh = cube},
                                {.type = BodyType::kKinematic});
  const Entity ball = AddBody({1.3f, 0, 0}, SphereCollider());
  for (int i = 1; i <= 60; ++i) {
    Move(pusher, {0.2f + static_cast<float>(i) * kDelta, 0, 0});
    Step(1);
  }
  EXPECT_GT(PositionOf(ball).x, 2.1f);
}

TEST_F(PhysicsWorldTest, ReportsBrokenMeshesOnce) {
  const AssetRef damaged{AssetId::Random()};
  files_[damaged.id] = "not a mesh";
  const Entity a = Add({0, 0, 0});
  scene_.Set(a, MeshCollider{.mesh = damaged});
  scene_.Set(a, SphereCollider());  // Still works.
  scene_.Set(Add({5, 0, 0}), MeshCollider());
  scene_.Set(Add({9, 0, 0}), MeshCollider{.mesh = {AssetId::Random()}});
  EXPECT_TRUE(world().Raycast({0, 5, 0}, {0, -1, 0}, 10));
  Move(a, {1, 0, 0});
  Step(3);
  EXPECT_THAT(log_->Entries(), SizeIs(3));
  EXPECT_THAT(Messages(), HasSubstr("it has no mesh"));
  EXPECT_THAT(Messages(), HasSubstr("no such asset"));
}

// ---- Problems --------------------------------------------------------------

TEST_F(PhysicsWorldTest, ExplainsWhatItCannotSimulate) {
  const Entity parent = Add({0, 0, 0});
  const Entity child = Add({0, 5, 0}, parent);
  scene_.Set(child, RigidBody());
  scene_.Set(child, BoxCollider());
  Step(10);
  EXPECT_FLOAT_EQ(PositionOf(child).y, 5);
  EXPECT_THAT(Messages(), HasSubstr("must be a root entity"));

  scene_.Set(Add({0, 0, 0}), BoxCollider{.layer = "typo"});
  Step(1);
  EXPECT_THAT(Messages(), HasSubstr("no layer \"typo\""));

  const Entity flat = AddBody({9, 0, 0}, BoxCollider());
  Scale(flat, {1, 0, 1});
  Step(1);
  EXPECT_THAT(Messages(), HasSubstr("size must be"));

  const Entity lost = AddBody({kNan, 0, 0}, BoxCollider());
  Move(AddBody({0, 0, 0}, BoxCollider()), {0, 1e30f, 0});
  Step(1);
  EXPECT_THAT(Messages(), HasSubstr("too far away"));
  Move(lost, {50, 0, 0});  // Works again.
  Step(1);
  EXPECT_TRUE(world().Velocity(lost).ok());
}

TEST_F(PhysicsWorldTest, ReportsTooManyBodies) {
  max_bodies_ = 3;
  std::vector<Entity> balls;
  balls.reserve(5);
  for (int i = 0; i < 5; ++i) {
    balls.push_back(
        AddBody({static_cast<float>(i) * 3, 0, 0}, SphereCollider()));
  }
  Step(1);
  const auto simulated = std::ranges::count_if(
      balls, [&](Entity ball) { return world().Velocity(ball).ok(); });
  EXPECT_EQ(simulated, 3);
  EXPECT_THAT(Messages(), HasSubstr("too many bodies"));
}

class AnyNumbersTest : public PhysicsWorldTest,
                       public testing::WithParamInterface<unsigned> {};
INSTANTIATE_TEST_SUITE_P(Seeds, AnyNumbersTest, testing::Range(1u, 31u));

TEST_P(AnyNumbersTest, DoNoHarm) {
  std::mt19937 random(GetParam());
  const float values[] = {0,     1,         -1,   1e-30f, 1e30f, -1e6f,
                          1e-4f, kInfinity, kNan, 3e38f,  0.5f,  1e5f};
  const auto pick = [&] { return values[random() % std::size(values)]; };
  const AssetRef cube{AssetId::Random()};
  files_[cube.id] = CubeFile(1);
  std::vector<Entity> entities;
  for (int i = 0; i < 40; ++i) {
    const Entity parent =
        i % 3 == 2 ? entities[random() % entities.size()] : kNullEntity;
    const Entity entity = Add({0, 0, 0}, parent);
    entities.push_back(entity);
    if (i % 2 == 0) scene_.Set(entity, BoxCollider{.is_trigger = i % 4 == 0});
    if (i % 5 == 0) scene_.Set(entity, SphereCollider());
    if (i % 3 == 0) scene_.Set(entity, CapsuleCollider());
    if (i % 7 == 0) scene_.Set(entity, MeshCollider{.mesh = cube});
    if (i % 4 != 3) {
      scene_.Set(entity, RigidBody{.type = static_cast<BodyType>(i % 3)});
    }
  }
  for (int i = 0; i < 300; ++i) {
    scene_.Edit<Transform>(entities[random() % entities.size()],
                           [&](Transform& t) {
                             (random() % 2 == 0 ? t.position : t.scale) =
                                 Vec3(pick(), pick(), pick());
                             if (random() % 4 == 0) {
                               t.rotation = {pick(), pick(), pick(), pick()};
                             }
                           });
    Step(1);
    world().Raycast({pick(), pick(), pick()}, {pick(), pick(), pick()}, pick());
    world().SphereCast({pick(), pick(), pick()}, pick(),
                       {pick(), pick(), pick()}, pick());
    world().OverlapBox({pick(), pick(), pick()}, {pick(), pick(), pick()},
                       {pick(), pick(), pick(), pick()});
    world().OverlapSphere({pick(), pick(), pick()}, pick());
  }
}

// A body at its highest speed is created again when its collider changes.
TEST_F(PhysicsWorldTest, KeepsTheHighestSpeed) {
  std::mt19937 random(1);  // NOLINT(bugprone-random-generator-seed)
  std::uniform_real_distribution<float> any(-1, 1);
  const Entity body = AddBody({0, 0, 0}, SphereCollider(),
                              {.linear_damping = 0, .gravity_scale = 0});
  Step(1);
  for (int i = 0; i < 300; ++i) {
    const Vec3 direction(any(random), any(random), any(random));
    ASSERT_EQ(world().SetVelocity(body, direction * 1e6f), OkStatus());
    ASSERT_EQ(world().SetAngularVelocity(body, direction * 1e6f), OkStatus());
    scene_.Set(body, SphereCollider{.radius = 1 + 0.1f * any(random)});
    Move(body, {0, 0, 0});
    Step(1);
    ASSERT_NEAR(glm::length(VelocityOf(body)), 500, 0.1f);
  }
}

// It touches many triangles at the start. Because of rounding, Jolt also
// reports some that are less deep inside than those before.
TEST_F(PhysicsWorldTest, CastsSpheresFromInsideOfMeshes) {
  std::mt19937 random(1);  // NOLINT(bugprone-random-generator-seed)
  std::uniform_real_distribution<float> any(-1, 1);
  const AssetRef cube{AssetId::Random()};
  files_[cube.id] = CubeFile(1);
  const Entity mesh = Add({0, 0, 0});
  scene_.Set(mesh, MeshCollider{.mesh = cube});
  for (int i = 0; i < 200; ++i) {
    const Vec3 position = Vec3(any(random), any(random), any(random)) * 10.0f;
    const Quat rotation(1, any(random), any(random), any(random));
    scene_.Edit<Transform>(mesh, [&](Transform& t) {
      t.position = position;
      t.rotation = glm::normalize(rotation);
    });
    const auto hit = world().SphereCast(position, 1, {1, 0, 0}, 3);
    ASSERT_TRUE(hit);
    EXPECT_EQ(hit->distance, 0);
  }
}

// Where squares of distances no longer fit in 32 bits.
TEST_F(PhysicsWorldTest, CastsSpheresAgainstHugeMeshes) {
  std::mt19937 random(1);  // NOLINT(bugprone-random-generator-seed)
  std::uniform_real_distribution<float> any(-1, 1);
  const AssetRef cube{AssetId::Random()};
  files_[cube.id] = CubeFile(1);
  const Entity mesh = Add({0, 0, 0});
  scene_.Set(mesh, MeshCollider{.mesh = cube});
  Scale(mesh, Vec3(1e5f));
  for (int i = 0; i < 2000; ++i) {
    const Vec3 origin(any(random), any(random), any(random));
    const Vec3 direction(any(random), any(random), any(random));
    world().SphereCast(origin * 3e5f, 1000, direction, 1e6f);
  }
  const auto hit = world().SphereCast({0, 50'100, 0}, 10, {0, -1, 0}, 1000);
  ASSERT_TRUE(hit);
  EXPECT_NEAR(hit->distance, 90, 0.1f);
}

TEST_F(PhysicsWorldTest, LimitsTheSizeOfScaledMeshes) {
  const AssetRef cube{AssetId::Random()};
  files_[cube.id] = CubeFile(1000);
  const Entity large = Add({0, 0, 0});
  scene_.Set(large, MeshCollider{.mesh = cube});
  Scale(large, {1, 100, 1});
  Step(1);
  EXPECT_THAT(log_->Entries(), SizeIs(0));
  Scale(large, {1, 1000, 1});
  Step(1);
  EXPECT_THAT(Messages(), HasSubstr("size must be"));
}

// ---- Events ----------------------------------------------------------------

class ContactTest : public PhysicsWorldTest {
 protected:
  // Runs steps and adds up the events.
  void Record(int count) {
    for (int i = 0; i < count; ++i) {
      Step(1);
      for (const ContactEvent& event : world().events()) {
        events_.push_back(event);
      }
    }
  }
  std::vector<ContactEvent::Kind> Kinds() const {
    std::vector<ContactEvent::Kind> kinds;
    kinds.reserve(events_.size());
    for (const ContactEvent& event : events_) kinds.push_back(event.kind);
    return kinds;
  }
  static constexpr auto kEnter = ContactEvent::Kind::kEnter;
  static constexpr auto kExit = ContactEvent::Kind::kExit;

  std::vector<ContactEvent> events_;
};

TEST_F(ContactTest, ReportsStartAndEndOnce) {
  const Entity floor = AddFloor();
  const Entity box =
      AddBody({0, 1.75f, 0}, BoxCollider(), {.linear_damping = 0});
  Record(240);
  ASSERT_TRUE(*world().IsAsleep(box));  // Which must not end the contact.
  ASSERT_THAT(Kinds(), ElementsAre(kEnter));
  const ContactEvent enter = events_[0];
  EXPECT_FALSE(enter.is_trigger);
  const bool box_first = enter.collider_a == box;
  EXPECT_EQ(box_first ? enter.collider_b : enter.collider_a, floor);
  EXPECT_EQ(box_first ? enter.body_b : enter.body_a, floor);
  EXPECT_NEAR(enter.normal.y, box_first ? -1 : 1, 1e-3f);
  EXPECT_NEAR(enter.point.y, 0, 0.1f);
  EXPECT_NEAR(enter.speed, 5, 0.25f);  // From 1.25 m: sqrt(2 * 10 * 1.25).

  ASSERT_EQ(world().Wake(box), OkStatus());
  Record(10);
  EXPECT_THAT(events_, SizeIs(1));
  ASSERT_EQ(world().SetVelocity(box, {0, 3, 0}), OkStatus());
  Record(20);
  EXPECT_THAT(Kinds(), ElementsAre(kEnter, kExit));
}

TEST_F(ContactTest, NormalPointsFromAToB) {
  // Jolt sorts by its own numbers. One that is used again, as here by the
  // floor, comes after new ones, although the floor is older than the box.
  const Entity first = AddBody({50, 0, 0}, BoxCollider());
  Step(1);
  scene_.Destroy(first);
  Step(1);
  const Entity floor = AddFloor();
  Step(1);
  const Entity box = AddBody({0, 0.6f, 0}, BoxCollider());
  Record(30);
  ASSERT_THAT(Kinds(), ElementsAre(kEnter));
  EXPECT_EQ(events_[0].collider_a, floor);
  EXPECT_EQ(events_[0].collider_b, box);
  EXPECT_NEAR(events_[0].normal.y, 1, 1e-3f);
  EXPECT_GT(events_[0].speed, 0.5f);
}

TEST_F(ContactTest, TriggersReportButDoNotStop) {
  const Entity zone = Add({0, 0, 0});
  scene_.Set(zone, BoxCollider{.size = {2, 2, 2}, .is_trigger = true});
  const Entity ball = AddBody({0, 5, 0}, SphereCollider());
  Record(120);
  ASSERT_THAT(Kinds(), ElementsAre(kEnter, kExit));
  EXPECT_TRUE(events_[0].is_trigger);
  EXPECT_LT(PositionOf(ball).y, -5);
}

TEST_F(ContactTest, SleepingInATriggerIsStillInside) {
  AddFloor();
  const Entity zone = Add({0, 1, 0});
  scene_.Set(zone, BoxCollider{.size = {4, 4, 4}, .is_trigger = true});
  const Entity box = AddBody({0, 0.5f, 0}, BoxCollider());
  Record(240);
  ASSERT_TRUE(*world().IsAsleep(box));
  EXPECT_THAT(Kinds(), ElementsAre(kEnter, kEnter));  // The floor and zone.
  events_.clear();
  Move(zone, {50, 0, 0});
  Record(5);
  ASSERT_THAT(Kinds(), ElementsAre(kExit));
  EXPECT_TRUE(events_[0].is_trigger);
}

TEST_F(ContactTest, DestroyingEndsContacts) {
  AddFloor();
  const Entity box = AddBody({0, 0.5f, 0}, BoxCollider());
  Record(240);
  ASSERT_THAT(Kinds(), ElementsAre(kEnter));
  scene_.Destroy(box);
  Record(3);
  ASSERT_THAT(Kinds(), ElementsAre(kEnter, kExit));
  EXPECT_TRUE(events_[1].collider_a == box || events_[1].collider_b == box);
}

TEST_F(ContactTest, BuildingABodyAgainIsNoNewContact) {
  AddFloor();
  const Entity box = AddBody({0, 0.5f, 0}, BoxCollider());
  Record(5);
  ASSERT_THAT(Kinds(), ElementsAre(kEnter));
  scene_.Edit<RigidBody>(box, [](RigidBody& b) { b.mass = 5; });
  Record(5);
  EXPECT_THAT(events_, SizeIs(1));
}

TEST_F(ContactTest, KinematicBodiesNoticeStaticTriggers) {
  const Entity zone = Add({5, 0, 0});
  scene_.Set(zone, BoxCollider{.is_trigger = true});
  const Entity player =
      AddBody({0, 0, 0}, CapsuleCollider(), {.type = BodyType::kKinematic});
  for (int i = 0; i < 100; ++i) {
    Move(player, {static_cast<float>(i) * 0.1f, 0, 0});
    Record(1);
  }
  EXPECT_THAT(Kinds(), ElementsAre(kEnter, kExit));
}

TEST_F(ContactTest, TellsCollidersOfABodyApart) {
  const Entity floor = AddFloor();
  const Entity body = AddBody({0, 1, 0}, BoxCollider{.size = {1, 1, 1}});
  const Entity foot = Add({2, 0, 0}, body);
  scene_.Set(foot, BoxCollider());
  const Entity sensor = Add({1, -0.5f, 0}, body);
  scene_.Set(sensor, SphereCollider{.is_trigger = true});
  Record(60);
  std::vector<Entity> touched;
  for (const ContactEvent& event : events_) {
    ASSERT_EQ(event.kind, kEnter);
    const bool floor_first = event.collider_a == floor;
    const Entity other = floor_first ? event.collider_b : event.collider_a;
    EXPECT_EQ(floor_first ? event.body_b : event.body_a, body);
    EXPECT_EQ(event.is_trigger, other == sensor);
    touched.push_back(other);
  }
  EXPECT_THAT(touched, testing::UnorderedElementsAre(body, foot, sensor));
  EXPECT_NEAR(PositionOf(body).y, 0.5f, 0.05f);
}

// ---- Layers ----------------------------------------------------------------

TEST(PhysicsLayersTest, HasLimitsAndNames) {
  PhysicsLayers layers;
  EXPECT_THAT(layers.names(), ElementsAre("default"));
  EXPECT_FALSE(layers.Add("").ok());
  EXPECT_EQ(layers.Add("default").code(), StatusCode::kAlreadyExists);
  for (int i = 1; i < kMaxPhysicsLayers; ++i) {
    ASSERT_EQ(layers.Add(std::to_string(i)), OkStatus());
  }
  EXPECT_EQ(layers.Add("one more").code(), StatusCode::kResourceExhausted);
  EXPECT_EQ(*layers.Find("3"), 3);
  EXPECT_FALSE(layers.Find("nothing").ok());
  EXPECT_TRUE(layers.Collide(3, 15));
  layers.SetCollision(15, 3, false);
  EXPECT_FALSE(layers.Collide(3, 15));
  EXPECT_FALSE(layers.Collide(15, 3));
  EXPECT_TRUE(layers.Collide(15, 15));
}

TEST_F(PhysicsWorldTest, LayersDecideWhatCollides) {
  ASSERT_EQ(layers_.Add("ghosts"), OkStatus());
  layers_.SetCollision(0, 1, false);
  AddFloor();
  const Entity ghost = AddBody({0, 1, 0}, BoxCollider{.layer = "ghosts"});
  const Entity box = AddBody({5, 1, 0}, BoxCollider());
  // One solid part is enough to hold it, although the other passes through.
  const Entity mixed = AddBody({-5, 1, 0}, BoxCollider{.layer = "ghosts"},
                               {.lock_rotation = {true, true, true}});
  scene_.Set(mixed, SphereCollider{.radius = 0.2f});
  Step(60);
  EXPECT_LT(PositionOf(ghost).y, -1);
  EXPECT_NEAR(PositionOf(box).y, 0.5f, 0.03f);
  EXPECT_NEAR(PositionOf(mixed).y, 0.2f, 0.03f);

  // Also for bodies that already rest there.
  Step(120);
  world().SetLayerCollision(0, 0, false);
  Step(30);
  EXPECT_LT(PositionOf(box).y, 0);
}

TEST_F(PhysicsWorldTest, LayersCanChangeForPartsOfARestingBody) {
  ASSERT_EQ(layers_.Add("core"), OkStatus());
  AddFloor();
  const Entity body = AddBody({0, 0.5f, 0}, BoxCollider(),
                              {.lock_rotation = {true, true, true}});
  scene_.Set(body, SphereCollider{.radius = 0.2f, .layer = "core"});
  // Rests, but not long enough to sleep, so that Jolt still uses the contacts
  // it has found before.
  Step(20);
  ASSERT_FALSE(*world().IsAsleep(body));
  world().SetLayerCollision(0, 0, false);
  Step(60);
  EXPECT_NEAR(PositionOf(body).y, 0.2f, 0.03f);  // Now stands on the sphere.
}

// ---- Queries ---------------------------------------------------------------

class QueryTest : public PhysicsWorldTest {
 protected:
  QueryTest() {
    EXPECT_EQ(layers_.Add("other"), OkStatus());
    for (int i = 0; i < 3; ++i) {
      boxes_.push_back(Add({static_cast<float>(i + 1) * 5, 0, 0}));
    }
    scene_.Set(boxes_[0], BoxCollider{.is_trigger = true});
    scene_.Set(boxes_[1], BoxCollider{.layer = "other"});
    scene_.Set(boxes_[2], BoxCollider());
  }

  std::vector<Entity> boxes_;  // At 5, 10 and 15 on the X axis.
};

TEST_F(QueryTest, RaycastFindsTheClosest) {
  const auto hit = world().Raycast({0, 0.2f, 0}, {3, 0, 0}, 100);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->collider, boxes_[1]);
  EXPECT_EQ(hit->body, boxes_[1]);
  EXPECT_NEAR(hit->distance, 9.5f, 1e-3f);
  EXPECT_NEAR(glm::distance(hit->point, Vec3(9.5f, 0.2f, 0)), 0, 1e-3f);
  EXPECT_NEAR(glm::distance(hit->normal, Vec3(-1, 0, 0)), 0, 1e-3f);

  EXPECT_FALSE(world().Raycast({0, 0, 0}, {1, 0, 0}, 9));
  EXPECT_FALSE(world().Raycast({0, 0, 0}, {-1, 0, 0}, 100));
  EXPECT_FALSE(world().Raycast({0, 0, 0}, {0, 0, 0}, 100));
  EXPECT_FALSE(world().Raycast({0, 0, 0}, {1, 0, 0}, -1));
  EXPECT_FALSE(world().Raycast({kNan, 0, 0}, {1, 0, 0}, 100));
  // Extreme lengths of the direction do not matter.
  EXPECT_TRUE(world().Raycast({0, 0, 0}, {3e38f, 0, 0}, 100));
  EXPECT_TRUE(world().Raycast({0, 0, 0}, {1e-38f, 0, 0}, 100));
}

TEST_F(QueryTest, OptionsChooseWhatCounts) {
  const auto first = [&](const QueryOptions& options) {
    const auto hit = world().Raycast({0, 0, 0}, {1, 0, 0}, 100, options);
    return hit ? hit->collider : kNullEntity;
  };
  EXPECT_EQ(first({.triggers = true}), boxes_[0]);
  EXPECT_EQ(first({.ignore = boxes_[1]}), boxes_[2]);
  EXPECT_EQ(first({.layers = 1}), boxes_[2]);
  EXPECT_EQ(first({.layers = 2}), boxes_[1]);
  EXPECT_EQ(first({.layers = 0}), kNullEntity);
}

TEST_F(QueryTest, RaycastAllIsSorted) {
  const auto hits =
      world().RaycastAll({20, 0, 0}, {-1, 0, 0}, 100, {.triggers = true});
  ASSERT_THAT(hits, SizeIs(3));
  EXPECT_EQ(hits[0].collider, boxes_[2]);
  EXPECT_EQ(hits[1].collider, boxes_[1]);
  EXPECT_EQ(hits[2].collider, boxes_[0]);
  EXPECT_NEAR(hits[2].distance, 14.5f, 1e-3f);
}

TEST_F(QueryTest, RayFromInsideHitsAtOnce) {
  const auto hit = world().Raycast({15, 0, 0}, {0, 2, 0}, 100);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->distance, 0);
  EXPECT_EQ(hit->normal, Vec3(0, -1, 0));
}

TEST_F(QueryTest, SphereCastIsAsWideAsTheSphere) {
  // Passes the box, whose top is at 0.5, by 0.2.
  EXPECT_FALSE(world().Raycast({0, 0.7f, 0}, {1, 0, 0}, 100));
  EXPECT_FALSE(world().SphereCast({0, 0.7f, 0}, 0.15f, {1, 0, 0}, 100));
  const auto hit = world().SphereCast({0, 0, 0}, 0.5f, {2, 0, 0}, 100);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->collider, boxes_[1]);
  EXPECT_NEAR(hit->distance, 9, 1e-2f);
  EXPECT_NEAR(hit->point.x, 9.5f, 1e-2f);
  EXPECT_NEAR(hit->normal.x, -1, 1e-3f);
  EXPECT_FALSE(world().SphereCast({0, 0, 0}, 0, {2, 0, 0}, 100));
}

TEST_F(QueryTest, OverlapFindsEachOnce) {
  EXPECT_THAT(world().OverlapSphere({12.5f, 0, 0}, 2.1f),
              ElementsAre(boxes_[1], boxes_[2]));
  EXPECT_THAT(world().OverlapSphere({12.5f, 0, 0}, 1.9f), IsEmpty());
  EXPECT_THAT(world().OverlapBox({7.5f, 0, 0}, {4.2f, 1, 1},
                                 glm::identity<Quat>(), {.triggers = true}),
              ElementsAre(boxes_[0], boxes_[1]));
  // Turned by 90 degrees, it is long along Z instead.
  EXPECT_THAT(
      world().OverlapBox({7.5f, 0, 0}, {4.2f, 1, 1},
                         QuatFromEulerDegrees({0, 90, 0}), {.triggers = true}),
      IsEmpty());
  EXPECT_THAT(world().OverlapBox({0, 0, 0}, {0, 1, 1}, glm::identity<Quat>()),
              IsEmpty());
}

TEST_F(QueryTest, SeeChangesWithoutAStep) {
  EXPECT_TRUE(world().Raycast({0, 0, 0}, {1, 0, 0}, 100));
  Move(boxes_[1], {0, 50, 0});
  EXPECT_EQ(world().Raycast({0, 0, 0}, {1, 0, 0}, 100)->collider, boxes_[2]);
  scene_.Destroy(boxes_[2]);
  EXPECT_FALSE(world().Raycast({0, 0, 0}, {1, 0, 0}, 100));
  const Entity lift =
      AddBody({3, 0, 0}, BoxCollider(), {.type = BodyType::kKinematic});
  EXPECT_EQ(world().Raycast({0, 0, 0}, {1, 0, 0}, 100)->collider, lift);
  Move(lift, {4, 0, 0});
  EXPECT_NEAR(world().Raycast({0, 0, 0}, {1, 0, 0}, 100)->distance, 3.5f,
              1e-3f);
}

// ---- Repeatability ---------------------------------------------------------

// Runs a pile of boxes that fall on each other, and returns every position and
// event.
std::vector<float> RunPile(JobSystem* jobs) {
  ComponentRegistry components;
  RegisterPhysicsComponents(components);
  Scene scene(components);
  Logger logger;
  PhysicsWorld world(
      scene, {.logger = &logger,
              .jobs = jobs,
              .load_asset = [](const AssetId&) -> StatusOr<std::string> {
                return Status(StatusCode::kNotFound, "");
              }});
  const Entity floor = scene.Create("Floor");
  scene.Set(floor, BoxCollider{.size = {50, 1, 50}});
  std::vector<Entity> boxes;
  const auto add = [&](const Vec3& position) {
    const Entity box = scene.Create("Box");
    scene.Set(box, Transform{.position = position});
    scene.Set(box, BoxCollider{.restitution = 0.2f});
    scene.Set(box, RigidBody());
    boxes.push_back(box);
  };
  for (int i = 0; i < 150; ++i) {
    add({static_cast<float>(i % 3) * 0.7f, 2 + static_cast<float>(i) * 0.6f,
         static_cast<float>(i % 5) * 0.4f});
  }
  std::vector<Entity> people;
  for (int i = 0; i < 4; ++i) {
    people.push_back(scene.Create("Person"));
    scene.Set(people.back(),
              Transform{.position = {static_cast<float>(i) - 3, 1.4f, 0.8f}});
    scene.Set(people.back(), CharacterController());
  }
  std::vector<float> result;
  for (int step = 0; step < 240; ++step) {
    // Into the falling boxes and each other.
    for (const Entity person : people) {
      EXPECT_EQ(world.MoveCharacter(person, {1, -1, 0}), OkStatus());
    }
    if (step % 20 == 10) {
      scene.Destroy(boxes[static_cast<size_t>(step) / 4]);
      boxes.erase(boxes.begin() + step / 4);
      add({0.3f, 30, 0});
    }
    world.Step(kDelta);
    for (const ContactEvent& event : world.events()) {
      result.push_back(event.kind == ContactEvent::Kind::kEnter ? 1.0f : 0.0f);
      result.insert(result.end(), {event.point.x, event.point.y, event.speed});
    }
  }
  boxes.insert(boxes.end(), people.begin(), people.end());
  for (const Entity box : boxes) {
    const Vec3 position = scene.TryGet<Transform>(box)->position;
    result.insert(result.end(), {position.x, position.y, position.z});
  }
  return result;
}

TEST(PhysicsRepeatabilityTest, ThreadsDoNotChangeTheResult) {
  const std::vector<float> expected = RunPile(nullptr);
  ASSERT_GT(expected.size(), 1000);
  EXPECT_EQ(RunPile(nullptr), expected);
  JobSystem none(0);
  EXPECT_EQ(RunPile(&none), expected);
  JobSystem several(4);
  for (int i = 0; i < 3; ++i) EXPECT_EQ(RunPile(&several), expected);
}

}  // namespace
}  // namespace moengine
