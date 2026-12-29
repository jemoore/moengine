// A small world for tests of physics.

#ifndef MOENGINE_PHYSICS_TESTS_PHYSICS_TEST_H_
#define MOENGINE_PHYSICS_TESTS_PHYSICS_TEST_H_

#include <gtest/gtest.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>

#include "moengine/assets/mesh.h"
#include "moengine/core/job_system.h"
#include "moengine/core/log.h"
#include "moengine/core/math.h"
#include "moengine/physics/components.h"
#include "moengine/physics/physics_world.h"
#include "moengine/scene/component_registry.h"
#include "moengine/scene/scene.h"

namespace moengine {

inline constexpr float kDelta = 1.0f / 60;

inline std::string CubeFile(float size) {
  Mesh mesh;
  for (int i = 0; i < 8; ++i) {
    mesh.vertices.push_back(
        {.position =
             Vec3(i & 1, i >> 1 & 1, i >> 2 & 1) * size - Vec3(size / 2)});
  }
  mesh.indices = {0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4,
                  2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5};
  mesh.submeshes.push_back({.index_count = 36});
  return EncodeMesh(mesh);
}

class PhysicsWorldTest : public testing::Test {
 protected:
  PhysicsWorldTest() {
    RegisterPhysicsComponents(components_);
    logger_.AddSink(log_);
  }

  PhysicsWorld& world() {
    if (!world_) {
      world_ = std::make_unique<PhysicsWorld>(
          scene_,
          PhysicsWorld::Options{
              .logger = &logger_,
              .jobs = jobs_,
              .load_asset = [this](const AssetId& id) -> StatusOr<std::string> {
                ++loads_;
                const auto it = files_.find(id);
                if (it == files_.end()) {
                  return Status(StatusCode::kNotFound, "no such asset");
                }
                return it->second;
              },
              .layers = layers_,
              .gravity = gravity_,
              .max_bodies = max_bodies_});
    }
    return *world_;
  }
  void Step(int count) {
    for (int i = 0; i < count; ++i) world().Step(kDelta);
  }
  // Runs until `done`, and returns the number of steps, or -1.
  int StepUntil(int limit, const std::function<bool()>& done) {
    for (int i = 1; i <= limit; ++i) {
      Step(1);
      if (done()) return i;
    }
    return -1;
  }

  Entity Add(const Vec3& position, Entity parent = kNullEntity) {
    const Entity entity = scene_.Create("Thing", parent);
    Move(entity, position);
    return entity;
  }
  template <typename Collider>
  Entity AddBody(const Vec3& position, const Collider& collider,
                 const RigidBody& body = {}) {
    const Entity entity = Add(position);
    scene_.Set(entity, collider);
    scene_.Set(entity, body);
    return entity;
  }
  // Its surface is at height 0.
  Entity AddFloor(float friction = 0.5f) {
    const Entity floor = Add({0, -0.5f, 0});
    scene_.Set(floor, BoxCollider{.size = {100, 1, 100}, .friction = friction});
    return floor;
  }
  void Move(Entity entity, const Vec3& position) {
    scene_.Edit<Transform>(entity,
                           [&](Transform& t) { t.position = position; });
  }
  void Scale(Entity entity, const Vec3& scale) {
    scene_.Edit<Transform>(entity, [&](Transform& t) { t.scale = scale; });
  }
  Vec3 PositionOf(Entity entity) const {
    return Vec3(scene_.WorldMatrix(entity)[3]);
  }
  Vec3 VelocityOf(Entity entity) { return *world().Velocity(entity); }
  std::string Messages() const {
    std::string all;
    for (const LogEntry& entry : log_->Entries()) all += entry.message + "\n";
    return all;
  }

  ComponentRegistry components_;
  Scene scene_{components_};
  Logger logger_;
  const std::shared_ptr<MemoryLogSink> log_ =
      std::make_shared<MemoryLogSink>(1000);
  JobSystem* jobs_ = nullptr;
  PhysicsLayers layers_;
  Vec3 gravity_ = Vec3(0, -10, 0);
  uint32_t max_bodies_ = 1000;
  std::map<AssetId, std::string> files_;
  int loads_ = 0;
  std::unique_ptr<PhysicsWorld> world_;
};

}  // namespace moengine

#endif  // MOENGINE_PHYSICS_TESTS_PHYSICS_TEST_H_
