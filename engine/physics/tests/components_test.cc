#include "moengine/physics/components.h"

#include <gtest/gtest.h>

#include "moengine/scene/scene.h"

namespace moengine {
namespace {

class PhysicsComponentsTest : public testing::Test {
 protected:
  PhysicsComponentsTest() { RegisterPhysicsComponents(components_); }

  Status Set(Entity entity, const char* type, const Json& fields) {
    return scene_.SetComponent(
        entity, **components_.types().FindComponent(type), fields);
  }

  ComponentRegistry components_;
  Scene scene_{components_};
};

TEST_F(PhysicsComponentsTest, SurviveSaving) {
  const Entity entity = scene_.Create("Crate");
  scene_.Set(entity, RigidBody{.type = BodyType::kKinematic,
                               .mass = 12,
                               .gravity_scale = -1,
                               .lock_rotation = {.x = true, .z = true},
                               .continuous = true});
  scene_.Set(entity, BoxCollider{.size = {1, 2, 3}, .layer = "walls"});
  scene_.Set(entity, SphereCollider{.radius = 3, .is_trigger = true});
  scene_.Set(entity, CapsuleCollider{.height = 5, .friction = 0.1f});
  const AssetRef mesh{AssetId::Random()};
  scene_.Set(entity, MeshCollider{.mesh = mesh, .convex = true});
  scene_.Set(entity, CharacterController{.height = 2, .step_height = 0});

  for (const char* const name :
       {"RigidBody", "BoxCollider", "SphereCollider", "CapsuleCollider",
        "MeshCollider", "CharacterController"}) {
    const StructInfo& type = **components_.types().FindComponent(name);
    const StatusOr<Json> saved = scene_.GetComponent(entity, type);
    ASSERT_TRUE(saved.ok()) << name;
    const Entity copy = scene_.Create("");
    EXPECT_EQ(scene_.AddComponent(copy, type, *saved), OkStatus()) << name;
    EXPECT_EQ(*scene_.GetComponent(copy, type), *saved) << name;
  }
  const StructInfo& body = **components_.types().FindComponent("RigidBody");
  const Json saved = *scene_.GetComponent(entity, body);
  EXPECT_EQ(saved["type"], "kinematic");
  EXPECT_EQ(saved["lock_rotation"]["z"], true);
}

TEST_F(PhysicsComponentsTest, RefuseSenselessNumbers) {
  const Entity entity = scene_.Create("");
  scene_.Set(entity, RigidBody());
  scene_.Set(entity, BoxCollider());
  EXPECT_FALSE(Set(entity, "RigidBody", {{"mass", 0}}).ok());
  EXPECT_FALSE(Set(entity, "BoxCollider", {{"size", {1, -1, 1}}}).ok());
  EXPECT_FALSE(Set(entity, "BoxCollider", {{"restitution", 2}}).ok());
  EXPECT_EQ(Set(entity, "BoxCollider", {{"friction", 2}}), OkStatus());
}

}  // namespace
}  // namespace moengine
