#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "physics_test.h"

namespace moengine {
namespace {

using testing::HasSubstr;
using testing::IsEmpty;

// 1.8 m high, so it stands at a height of 0.9 m.
class CharacterTest : public PhysicsWorldTest {
 protected:
  Entity AddCharacter(const Vec3& position,
                      const CharacterController& character = {}) {
    const Entity entity = Add(position);
    scene_.Set(entity, character);
    return entity;
  }
  // Its top is at `height`.
  Entity AddBlock(const Vec3& middle_of_top, const Vec3& size) {
    const Entity block = Add(middle_of_top - Vec3(0, size.y / 2, 0));
    scene_.Set(block, BoxCollider{.size = size});
    return block;
  }
  // A slope that rises towards +X from the origin.
  void AddSlope(float angle) {
    const Entity slope = Add({0, 0, 0});
    const Quat rotation = glm::angleAxis(angle, Vec3(0, 0, 1));
    scene_.Edit<Transform>(slope, [&](Transform& t) {
      t.rotation = rotation;
      t.position = rotation * Vec3(0, -0.5f, 0);
    });
    scene_.Set(slope, BoxCollider{.size = {100, 1, 100}});
  }
  // As a game would do it: walks, and falls while it is not on the ground.
  void Walk(Entity entity, const Vec3& velocity, int steps) {
    for (int i = 0; i < steps; ++i) {
      const bool grounded = *world().IsGrounded(entity);
      falling_ = grounded ? 0 : falling_ + gravity_.y * kDelta;
      ASSERT_EQ(world().MoveCharacter(entity, velocity + Vec3(0, falling_, 0)),
                OkStatus());
      Step(1);
    }
  }
  float falling_ = 0;
};

TEST_F(CharacterTest, WalksOnTheFloor) {
  AddFloor();
  const Entity person = AddCharacter({0, 0.9f, 0});
  EXPECT_TRUE(*world().IsGrounded(person));
  Walk(person, {2, 0, 1}, 60);
  EXPECT_NEAR(PositionOf(person).x, 2, 1e-3f);
  EXPECT_NEAR(PositionOf(person).y, 0.9f, 3e-3f);
  EXPECT_NEAR(PositionOf(person).z, 1, 1e-3f);
  EXPECT_NEAR(VelocityOf(person).x, 2, 1e-2f);
  const std::optional<Vec3> normal = *world().GroundNormal(person);
  ASSERT_TRUE(normal);
  EXPECT_NEAR(normal->y, 1, 1e-3f);
  EXPECT_THAT(Messages(), IsEmpty());
}

TEST_F(CharacterTest, StandsUprightOrNotAsItsEntityDoes) {
  AddFloor();
  const Entity person = AddCharacter({0, 0.3f, 0});
  scene_.Edit<Transform>(person, [](Transform& t) {
    t.rotation = glm::angleAxis(glm::radians(90.0f), Vec3(1, 0, 0));
  });
  EXPECT_TRUE(*world().IsGrounded(person));
  Walk(person, {1, 0, 0}, 60);
  EXPECT_NEAR(PositionOf(person).x, 1, 1e-2f);
  EXPECT_NEAR(PositionOf(person).y, 0.3f, 5e-3f);
}

TEST_F(CharacterTest, StaysWhereItIsWithoutMove) {
  const Entity person = AddCharacter({0, 5, 0});
  ASSERT_EQ(world().MoveCharacter(person, {1, 0, 0}), OkStatus());
  Step(10);
  EXPECT_NEAR(PositionOf(person).x, kDelta, 1e-5f);  // Only the first step.
  EXPECT_FLOAT_EQ(PositionOf(person).y, 5);
  EXPECT_EQ(VelocityOf(person), Vec3(0));
  EXPECT_FALSE(*world().IsGrounded(person));
  EXPECT_FALSE(*world().GroundNormal(person));
}

TEST_F(CharacterTest, FallsAndLands) {
  AddFloor();
  const Entity person = AddCharacter({0, 3, 0});
  EXPECT_FALSE(*world().IsGrounded(person));
  Walk(person, Vec3(0), 30);
  EXPECT_LT(VelocityOf(person).y, -4);
  Walk(person, Vec3(0), 60);
  EXPECT_TRUE(*world().IsGrounded(person));
  EXPECT_NEAR(PositionOf(person).y, 0.9f, 5e-3f);
}

TEST_F(CharacterTest, Jumps) {
  AddFloor();
  const Entity person = AddCharacter({0, 0.9f, 0});
  float speed = 5;
  float highest = 0;
  for (int i = 0; i < 50; ++i) {
    ASSERT_EQ(world().MoveCharacter(person, {0, speed, 0}), OkStatus());
    Step(1);
    speed -= 10 * kDelta;
    highest = std::max(highest, PositionOf(person).y);
  }
  EXPECT_NEAR(highest, 0.9f + 5 * 5 / 20.0f, 0.05f);  // v^2 / 2g.
}

TEST_F(CharacterTest, SlidesAlongWalls) {
  AddFloor();
  AddBlock({1.8f, 5, 0}, {1, 5, 20});  // Its side is at 1.3 m.
  const Entity person = AddCharacter({0, 0.9f, 0});
  Walk(person, {3, 0, 1}, 120);
  EXPECT_NEAR(PositionOf(person).x, 1, 0.01f);
  EXPECT_NEAR(PositionOf(person).z, 2, 0.1f);
  EXPECT_NEAR(VelocityOf(person).x, 0, 1e-2f);  // What it really does.
}

TEST_F(CharacterTest, ClimbsStepsUpToItsStepHeight) {
  AddFloor();
  AddBlock({6, 0.25f, 0}, {10, 0.25f, 4});
  AddBlock({6, 0.4f, 10}, {10, 0.4f, 4});
  const Entity low = AddCharacter({0, 0.9f, 0});
  const Entity high = AddCharacter({0, 0.9f, 10});
  Walk(low, {2, 0, 0}, 120);
  EXPECT_GT(PositionOf(low).x, 3.5f);
  EXPECT_NEAR(PositionOf(low).y, 0.9f + 0.25f, 0.01f);
  Walk(high, {2, 0, 0}, 120);
  EXPECT_NEAR(PositionOf(high).x, 0.7f, 0.02f);
  EXPECT_NEAR(PositionOf(high).y, 0.9f, 0.01f);
}

TEST_F(CharacterTest, WalksDownStepsWithoutFalling) {
  AddFloor();
  AddBlock({-5, 0.25f, 0}, {10, 0.25f, 4});
  const Entity person = AddCharacter({-1, 0.9f + 0.25f, 0});
  int in_air = 0;
  for (int i = 0; i < 60; ++i) {
    Walk(person, {2, 0, 0}, 1);
    if (!*world().IsGrounded(person)) ++in_air;
  }
  // Only while it leaves the edge. Falling as far would take 13 steps.
  EXPECT_LE(in_air, 1);
  EXPECT_NEAR(PositionOf(person).y, 0.9f, 0.01f);
}

TEST_F(CharacterTest, ClimbsSlopesThatAreNotTooSteep) {
  AddSlope(glm::radians(35.0f));
  const Entity person = AddCharacter({0, 1.1f, 0});
  Walk(person, Vec3(0), 30);
  ASSERT_TRUE(*world().IsGrounded(person));
  const Vec3 normal = **world().GroundNormal(person);
  EXPECT_NEAR(std::acos(normal.y), glm::radians(35.0f), 0.01f);
  const Vec3 start = PositionOf(person);
  Walk(person, Vec3(0), 60);
  EXPECT_NEAR(glm::distance(PositionOf(person), start), 0, 0.01f);
  Walk(person, {2, 0, 0}, 60);
  EXPECT_GT(PositionOf(person).y, start.y + 0.7f);
}

TEST_F(CharacterTest, CannotClimbSteepSlopes) {
  AddSlope(glm::radians(60.0f));
  const Entity person = AddCharacter({0, 1.6f, 0});
  Walk(person, Vec3(0), 10);
  EXPECT_FALSE(*world().IsGrounded(person));
  const float height = PositionOf(person).y;
  Walk(person, {2, 0, 0}, 60);
  EXPECT_LT(PositionOf(person).y, height);

  // The same slope is fine for a goat.
  scene_.Edit<CharacterController>(
      person, [](CharacterController& c) { c.max_slope = 1.2f; });
  falling_ = 0;
  Walk(person, Vec3(0), 5);
  EXPECT_TRUE(*world().IsGrounded(person));
}

TEST_F(CharacterTest, RidesOnPlatforms) {
  const Entity platform = Add({0, -0.5f, 0});
  scene_.Set(platform, BoxCollider{.size = {4, 1, 4}});
  scene_.Set(platform, RigidBody{.type = BodyType::kKinematic});
  const Entity person = AddCharacter({0, 0.9f, 0});
  Walk(person, Vec3(0), 5);
  for (int i = 1; i <= 60; ++i) {
    const float t = static_cast<float>(i) * kDelta;
    Move(platform, {2 * t, -0.5f + t, 0});
    Walk(person, Vec3(0), 1);
  }
  EXPECT_NEAR(PositionOf(person).x, 2, 0.05f);
  EXPECT_NEAR(PositionOf(person).y, 1.9f, 0.03f);
  for (int i = 1; i <= 60; ++i) {
    const float t = static_cast<float>(i) * kDelta;
    Move(platform, {2, 0.5f - t, 0});
    Walk(person, Vec3(0), 1);
  }
  EXPECT_NEAR(PositionOf(person).y, 0.9f, 0.03f);
}

TEST_F(CharacterTest, PushesOnlyWhatIsLightEnough) {
  AddFloor();
  const Entity light = AddBody({1, 0.5f, 0}, BoxCollider(), {.mass = 20});
  const Entity heavy = AddBody({1, 0.5f, 10}, BoxCollider(), {.mass = 1000});
  const Entity a = AddCharacter({0, 0.9f, 0});
  const Entity b = AddCharacter({0, 0.9f, 10});
  Walk(a, {2, 0, 0}, 60);
  Walk(b, {2, 0, 0}, 60);
  EXPECT_GT(PositionOf(light).x, 1.5f);
  // 500 N are not enough to overcome 5000 N of friction.
  EXPECT_NEAR(PositionOf(heavy).x, 1, 0.01f);
  EXPECT_NEAR(PositionOf(b).x, 0.2f, 0.02f);
}

TEST_F(CharacterTest, CharactersStopEachOther) {
  AddFloor();
  const Entity a = AddCharacter({0, 0.9f, 0});
  const Entity b = AddCharacter({2, 0.9f, 0});
  Walk(a, {3, 0, 0}, 120);
  EXPECT_NEAR(PositionOf(a).x, 1.4f, 0.03f);
  EXPECT_NEAR(PositionOf(b).x, 2, 0.01f);
}

TEST_F(CharacterTest, PassesThroughTriggersAndOtherLayers) {
  ASSERT_EQ(layers_.Add("ghosts"), OkStatus());
  layers_.SetCollision(0, 1, false);
  AddFloor();
  const Entity zone = Add({1, 1, 0});
  scene_.Set(zone, BoxCollider{.is_trigger = true});
  const Entity ghost = Add({3, 1, 0});
  scene_.Set(ghost, BoxCollider{.layer = "ghosts"});
  // One body with both, so that it cannot be left out as a whole.
  const Entity both = Add({5, 1, 0});
  scene_.Set(both, BoxCollider{.layer = "ghosts"});
  scene_.Set(both, SphereCollider{.is_trigger = true});
  const Entity person = AddCharacter({-1, 0.9f, 0});
  std::vector<std::string> events;
  for (int i = 0; i < 240; ++i) {
    Walk(person, {2, 0, 0}, 1);
    for (const ContactEvent& event : world().events()) {
      if (event.collider_a != zone && event.collider_b != zone) continue;
      EXPECT_TRUE(event.is_trigger);
      EXPECT_TRUE(event.collider_a == person || event.collider_b == person);
      events.emplace_back(event.kind == ContactEvent::Kind::kEnter ? "enter"
                                                                   : "exit");
    }
  }
  EXPECT_NEAR(PositionOf(person).x, 7, 0.02f);
  EXPECT_THAT(events, testing::ElementsAre("enter", "exit"));
}

TEST_F(CharacterTest, TouchingAWallIsOneContact) {
  AddFloor();
  const Entity wall = AddBlock({1.8f, 5, 0}, {1, 5, 20});
  const Entity person = AddCharacter({0, 0.9f, 0});
  int contacts = 0;
  for (int i = 0; i < 180; ++i) {
    Walk(person, {2, 0, 0.5f}, 1);
    for (const ContactEvent& event : world().events()) {
      if (event.collider_a == wall || event.collider_b == wall) ++contacts;
    }
  }
  EXPECT_EQ(contacts, 1);
}

TEST_F(CharacterTest, QueriesFindIt) {
  const Entity person = AddCharacter({0, 0, 0});
  const auto hit = world().Raycast({5, 0, 0}, {-1, 0, 0}, 10);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->body, person);
  EXPECT_NEAR(hit->point.x, 0.3f, 0.011f);
  EXPECT_FALSE(world().Raycast({5, 0, 0}, {-1, 0, 0}, 10, {.ignore = person}));
}

TEST_F(CharacterTest, CollidersBelowMoveAlong) {
  AddFloor();
  const Entity person = AddCharacter({0, 0.9f, 0});
  const Entity sword = Add({1, 0, 0}, person);
  scene_.Set(sword, BoxCollider{.size = Vec3(0.5f), .is_trigger = true});
  // In the way of the sword, but not of the person.
  AddBlock({2, 2, 0.75f}, {0.5f, 2, 0.5f});
  scene_.Edit<Transform>(sword, [](Transform& t) { t.position.z = 0.6f; });
  Walk(person, {2, 0, 0}, 60);
  EXPECT_NEAR(PositionOf(person).x, 2, 0.02f);
  const auto hit =
      world().Raycast({3, 5, 0.6f}, {0, -1, 0}, 10, {.triggers = true});
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->collider, sword);
  EXPECT_EQ(hit->body, person);
}

TEST_F(CharacterTest, TeleportsWithoutTouchingWhatIsBetween) {
  AddFloor();
  // Close to where it starts, so that a sudden velocity would hit it.
  const Entity box = AddBody({0.81f, 0.5f, 0}, BoxCollider());
  const Entity person = AddCharacter({0, 0.9f, 0});
  Walk(person, Vec3(0), 60);
  const float before = PositionOf(box).x;
  Move(person, {10, 0.9f, 0});
  EXPECT_TRUE(*world().IsGrounded(person));
  Walk(person, Vec3(0), 10);
  EXPECT_NEAR(PositionOf(person).x, 10, 1e-3f);
  EXPECT_NEAR(PositionOf(box).x, before, 1e-3f);
  EXPECT_NEAR(VelocityOf(person).x, 0, 1e-3f);
  Move(person, {10, 5, 0});
  EXPECT_FALSE(*world().IsGrounded(person));
}

TEST_F(CharacterTest, CanCrouch) {
  AddFloor();
  // A tunnel, 1.2 m high.
  const Entity roof = Add({5, 1.7f, 0});
  scene_.Set(roof, BoxCollider{.size = {6, 1, 4}});
  const Entity person = AddCharacter({0, 0.9f, 0});
  Walk(person, {2, 0, 0}, 120);
  EXPECT_LT(PositionOf(person).x, 2.1f);
  // A change of size does not lose what was asked for before.
  ASSERT_EQ(world().MoveCharacter(person, {-3, 0, 0}), OkStatus());
  const float x = PositionOf(person).x;
  scene_.Edit<CharacterController>(
      person, [](CharacterController& c) { c.height = 1; });
  Move(person, {x, 0.5f, 0});
  Step(1);
  EXPECT_NEAR(PositionOf(person).x, x - 3 * kDelta, 1e-3f);
  Walk(person, {2, 0, 0}, 120);
  EXPECT_GT(PositionOf(person).x, 5);
  EXPECT_NEAR(PositionOf(person).y, 0.5f, 0.01f);
}

TEST_F(CharacterTest, OffsetAndScaleApply) {
  AddFloor();
  const Entity person = AddCharacter({0, 0, 0}, {.offset = {0, 0.9f, 0}});
  const Entity giant = AddCharacter({5, 1.8f, 0});
  Scale(giant, Vec3(2));
  EXPECT_TRUE(*world().IsGrounded(person));
  EXPECT_TRUE(*world().IsGrounded(giant));
  Walk(person, {1, 0, 0}, 30);
  EXPECT_NEAR(PositionOf(person).y, 0, 5e-3f);
}

TEST_F(CharacterTest, TurningKeepsItInPlace) {
  AddFloor();
  const Entity person = AddCharacter({0, 0.9f, 0});
  for (int i = 0; i < 60; ++i) {
    scene_.Edit<Transform>(person, [&](Transform& t) {
      t.rotation = glm::angleAxis(static_cast<float>(i) * 0.1f, Vec3(0, 1, 0));
    });
    Walk(person, {1, 0, 0}, 1);
  }
  EXPECT_NEAR(PositionOf(person).x, 1, 1e-2f);
  const Quat rotation = scene_.TryGet<Transform>(person)->rotation;
  EXPECT_EQ(rotation, glm::angleAxis(5.9f, Vec3(0, 1, 0)));
}

TEST_F(CharacterTest, SurvivesTheGroundGoingAway) {
  const Entity floor = AddFloor();
  const Entity person = AddCharacter({0, 0.9f, 0});
  Walk(person, Vec3(0), 5);
  scene_.Destroy(floor);
  Walk(person, Vec3(0), 30);
  EXPECT_LT(PositionOf(person).y, 0);
  EXPECT_FALSE(*world().IsGrounded(person));
  scene_.Destroy(person);
  Step(1);
  EXPECT_FALSE(world().IsGrounded(person).ok());
}

TEST_F(CharacterTest, ExplainsMistakes) {
  const Entity parent = Add({0, 0, 0});
  const Entity child = Add({0, 0, 0}, parent);
  scene_.Set(child, CharacterController());
  EXPECT_FALSE(world().MoveCharacter(child, {1, 0, 0}).ok());
  EXPECT_THAT(Messages(), HasSubstr("a character must be a root entity"));

  EXPECT_FALSE(world().MoveCharacter(parent, {1, 0, 0}).ok());
  EXPECT_FALSE(world().IsGrounded(parent).ok());
  EXPECT_FALSE(world().GroundNormal(parent).ok());

  const Entity person = AddCharacter({5, 0, 0});
  scene_.Set(person, RigidBody());
  EXPECT_FALSE(world().AddForce(person, {1, 0, 0}).ok());
  EXPECT_THAT(Messages(), HasSubstr("does not use its RigidBody"));
  const float nan = std::numeric_limits<float>::quiet_NaN();
  EXPECT_FALSE(world().MoveCharacter(person, {nan, 0, 0}).ok());
  EXPECT_EQ(world().MoveCharacter(person, {1e30f, 0, 0}), OkStatus());
  Step(1);
  EXPECT_NEAR(PositionOf(person).x, 5 + 500 * kDelta, 0.1f);

  const Entity tiny = AddCharacter({0, 9, 0});
  Scale(tiny, Vec3(1e-6f));
  EXPECT_FALSE(world().IsGrounded(tiny).ok());
  EXPECT_THAT(Messages(), HasSubstr("its size must be"));
}

}  // namespace
}  // namespace moengine
