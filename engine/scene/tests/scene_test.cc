#include "moengine/scene/scene.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <utility>
#include <vector>

#include "test_components.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::IsEmpty;
using testing::UnorderedElementsAre;

class SceneTest : public testing::Test {
 protected:
  SceneTest() { RegisterTestComponents(components_); }

  const StructInfo& Type(const char* name) const {
    return **components_.types().FindComponent(name);
  }
  Vec3 WorldPosition(Entity entity) const {
    return Vec3(scene_.WorldMatrix(entity)[3]);
  }
  void Move(Entity entity, const Vec3& position) {
    scene_.Edit<Transform>(entity,
                           [&](Transform& t) { t.position = position; });
  }

  ComponentRegistry components_;
  Scene scene_{components_};
};

TEST_F(SceneTest, CreatesAndFindsEntities) {
  const Entity a = scene_.Create("A");
  const Entity b = scene_.Create("A", a);
  EXPECT_EQ(scene_.size(), 2);
  EXPECT_NE(scene_.Id(a), scene_.Id(b));
  EXPECT_EQ(*scene_.FindById(scene_.Id(b)), b);
  EXPECT_EQ(scene_.TryGet<Name>(b)->name, "A");
  EXPECT_EQ(*scene_.TryGet<Transform>(b), Transform());
  EXPECT_EQ(scene_.FindById(EntityId::Random()).status().code(),
            StatusCode::kNotFound);

  EXPECT_EQ(scene_.CreateWithId(scene_.Id(a), "C").status().code(),
            StatusCode::kAlreadyExists);
  EXPECT_EQ(scene_.CreateWithId(EntityId(), "C").status().code(),
            StatusCode::kInvalidArgument);
  EXPECT_EQ(scene_.size(), 2);
}

TEST_F(SceneTest, HierarchyVersionChangesOnlyWithTheHierarchy) {
  uint64_t last = scene_.hierarchy_version();
  const auto changed = [&] {
    return std::exchange(last, scene_.hierarchy_version()) != last;
  };
  const Entity a = scene_.Create("A");
  EXPECT_TRUE(changed());
  const Entity b = scene_.Create("B");
  changed();
  ASSERT_EQ(scene_.SetParent(b, a), OkStatus());
  EXPECT_TRUE(changed());
  Move(b, {1, 0, 0});
  scene_.Set(b, Health());
  scene_.Remove<Health>(b);
  scene_.QueueDestroy(b);
  EXPECT_THAT(scene_.queued_destroys(), testing::ElementsAre(b));
  EXPECT_FALSE(changed());
  scene_.ApplyQueuedDestroys();
  EXPECT_TRUE(changed());
  EXPECT_TRUE(scene_.queued_destroys().empty());
}

TEST_F(SceneTest, VersionChangesWithEverything) {
  uint64_t last = scene_.version();
  const auto changed = [&] {
    return std::exchange(last, scene_.version()) != last;
  };
  const Entity a = scene_.Create("A");
  EXPECT_TRUE(changed());
  const Entity b = scene_.Create("B");
  EXPECT_TRUE(changed());
  ASSERT_EQ(scene_.SetParent(b, a), OkStatus());
  EXPECT_TRUE(changed());
  Move(b, {1, 0, 0});
  EXPECT_TRUE(changed());
  scene_.Set(b, Health());
  EXPECT_TRUE(changed());
  scene_.Remove<Health>(b);
  EXPECT_TRUE(changed());
  ASSERT_EQ(scene_.AddComponent(b, Type("Health")), OkStatus());
  EXPECT_TRUE(changed());
  ASSERT_EQ(scene_.SetComponent(b, Type("Health"), {{"points", 1}}),
            OkStatus());
  EXPECT_TRUE(changed());
  ASSERT_EQ(scene_.RemoveComponent(b, Type("Health")), OkStatus());
  EXPECT_TRUE(changed());
  scene_.QueueDestroy(b);
  EXPECT_FALSE(changed());  // Nothing has happened yet.
  scene_.ApplyQueuedDestroys();
  EXPECT_TRUE(changed());

  // Reading is no change.
  scene_.WorldMatrix(a);
  scene_.ForEach<Name>([](Entity, const Name&) {});
  EXPECT_FALSE(changed());
}

TEST_F(SceneTest, RecognizesHandlesOfDestroyedEntities) {
  const Entity first = scene_.Create("");
  scene_.Destroy(first);
  // More often than a small counter in the handle could tell apart.
  for (int i = 0; i < 100'000; ++i) {
    const Entity entity = scene_.Create("");
    ASSERT_NE(entity, first);
    ASSERT_FALSE(scene_.IsAlive(first));
    scene_.Destroy(entity);
  }
  EXPECT_FALSE(scene_.IsAlive(kNullEntity));
  EXPECT_EQ(scene_.size(), 0);
}

TEST_F(SceneTest, DestroysEverythingBelow) {
  const Entity root = scene_.Create("root");
  const Entity other = scene_.Create("other");
  const Entity child = scene_.Create("child", root);
  const Entity grandchild = scene_.Create("grandchild", child);
  const Entity sibling = scene_.Create("sibling", root);
  const EntityId id = scene_.Id(grandchild);
  scene_.Destroy(child);
  EXPECT_FALSE(scene_.IsAlive(child));
  EXPECT_FALSE(scene_.IsAlive(grandchild));
  EXPECT_FALSE(scene_.FindById(id).ok());
  EXPECT_THAT(scene_.Children(root), ElementsAre(sibling));
  scene_.Destroy(root);
  EXPECT_THAT(scene_.Roots(), ElementsAre(other));
  EXPECT_EQ(scene_.size(), 1);
}

TEST_F(SceneTest, QueuesDestroys) {
  const Entity parent = scene_.Create("parent");
  const Entity child = scene_.Create("child", parent);
  scene_.ForEach<Name>([&](Entity entity, const Name&) {
    scene_.QueueDestroy(entity);
    scene_.QueueDestroy(entity);
    EXPECT_TRUE(scene_.IsAlive(entity));
  });
  scene_.ApplyQueuedDestroys();
  EXPECT_FALSE(scene_.IsAlive(parent));
  EXPECT_FALSE(scene_.IsAlive(child));
  scene_.Create("new");
  scene_.ApplyQueuedDestroys();
  EXPECT_EQ(scene_.size(), 1);
}

TEST_F(SceneTest, KeepsTheHierarchyInOrder) {
  const Entity a = scene_.Create("a");
  const Entity b = scene_.Create("b");
  const Entity a1 = scene_.Create("a1", a);
  const Entity a2 = scene_.Create("a2", a);
  const Entity a11 = scene_.Create("a11", a1);
  EXPECT_THAT(scene_.InOrder(), ElementsAre(a, a1, a11, a2, b));

  ASSERT_EQ(scene_.SetParent(a1, kNullEntity), OkStatus());
  EXPECT_THAT(scene_.InOrder(), ElementsAre(a, a2, b, a1, a11));
  ASSERT_EQ(scene_.SetParent(a1, a), OkStatus());
  EXPECT_THAT(scene_.InOrder(), ElementsAre(a, a2, a1, a11, b));
  EXPECT_EQ(scene_.Parent(a1), a);
  EXPECT_EQ(scene_.Parent(a), kNullEntity);
}

TEST_F(SceneTest, RefusesCycles) {
  const Entity a = scene_.Create("a");
  const Entity b = scene_.Create("b", a);
  const Entity c = scene_.Create("c", b);
  EXPECT_FALSE(scene_.SetParent(a, a).ok());
  EXPECT_FALSE(scene_.SetParent(a, c).ok());
  EXPECT_THAT(scene_.InOrder(), ElementsAre(a, b, c));
}

TEST_F(SceneTest, UpdatesWorldMatricesBelowAChange) {
  const Entity a = scene_.Create("a");
  const Entity b = scene_.Create("b", a);
  const Entity c = scene_.Create("c", b);
  Move(a, {1, 0, 0});
  Move(b, {0, 2, 0});
  Move(c, {0, 0, 3});
  EXPECT_EQ(WorldPosition(c), Vec3(1, 2, 3));

  Move(a, {10, 0, 0});
  EXPECT_EQ(WorldPosition(c), Vec3(10, 2, 3));
  Move(b, {0, 20, 0});
  Move(a, {0, 0, 0});
  EXPECT_EQ(WorldPosition(b), Vec3(0, 20, 0));
  EXPECT_EQ(WorldPosition(c), Vec3(0, 20, 3));

  scene_.Set<Transform>(a, {.position = {5, 0, 0}, .scale = Vec3(2)});
  EXPECT_EQ(WorldPosition(c), Vec3(5, 40, 6));
  ASSERT_EQ(
      scene_.SetComponent(a, Type("Transform"), {{"position", {0, 0, 0}}}),
      OkStatus());
  EXPECT_EQ(WorldPosition(c), Vec3(0, 40, 6));
  ASSERT_EQ(scene_.SetParent(b, kNullEntity), OkStatus());
  EXPECT_EQ(WorldPosition(c), Vec3(0, 20, 3));
}

TEST_F(SceneTest, CanKeepAnEntityInPlace) {
  const Entity parent = scene_.Create("parent");
  scene_.Set<Transform>(parent, {.position = {5, 1, 0},
                                 .rotation = QuatFromEulerDegrees({0, 90, 0}),
                                 .scale = Vec3(2)});
  const Entity child = scene_.Create("child");
  Move(child, {1, 2, 3});
  ASSERT_EQ(scene_.SetParent(child, parent, Scene::Keep::kWorld), OkStatus());
  EXPECT_LT(glm::distance(WorldPosition(child), Vec3(1, 2, 3)), 1e-5f);
  EXPECT_NE(scene_.TryGet<Transform>(child)->position, Vec3(1, 2, 3));

  // Nothing can be kept in place below a scale of zero.
  const Entity flat = scene_.Create("flat");
  scene_.Set<Transform>(flat, {.scale = {1, 0, 1}});
  EXPECT_FALSE(scene_.SetParent(child, flat, Scene::Keep::kWorld).ok());
  EXPECT_EQ(scene_.Parent(child), parent);
  EXPECT_LT(glm::distance(WorldPosition(child), Vec3(1, 2, 3)), 1e-5f);
}

TEST_F(SceneTest, HandlesVeryDeepHierarchies) {
  constexpr int kDepth = 200'000;
  const Entity root = scene_.Create("");
  Entity deepest = root;
  for (int i = 0; i < kDepth; ++i) {
    deepest = scene_.Create("", deepest);
  }
  Move(root, {1, 0, 0});
  EXPECT_EQ(WorldPosition(deepest), Vec3(1, 0, 0));
  Move(root, {2, 0, 0});
  EXPECT_EQ(WorldPosition(deepest), Vec3(2, 0, 0));
  EXPECT_EQ(scene_.InOrder().back(), deepest);
  scene_.Destroy(root);
  EXPECT_EQ(scene_.size(), 0);
}

TEST_F(SceneTest, AddsEditsAndRemovesComponents) {
  const Entity a = scene_.Create("a");
  const Entity b = scene_.Create("b");
  EXPECT_EQ(scene_.TryGet<Health>(a), nullptr);
  scene_.Set<Health>(a, {.points = 5});
  scene_.Set<Health>(b, {});
  scene_.Set<Marker>(b, {});
  scene_.Edit<Health>(a, [](Health& health) { ++health.points; });
  EXPECT_EQ(scene_.TryGet<Health>(a)->points, 6);

  std::vector<Entity> found;
  scene_.ForEach<Health>(
      [&](Entity entity, const Health&) { found.push_back(entity); });
  EXPECT_THAT(found, UnorderedElementsAre(a, b));
  found.clear();
  scene_.ForEach<Health, Marker>(
      [&](Entity entity, const Health& health, const Marker&) {
        EXPECT_EQ(health.points, 100);
        found.push_back(entity);
      });
  EXPECT_THAT(found, ElementsAre(b));

  scene_.Remove<Health>(a);
  EXPECT_EQ(scene_.TryGet<Health>(a), nullptr);
}

TEST_F(SceneTest, AllowsCreatingEntitiesDuringForEach) {
  for (int i = 0; i < 100; ++i) scene_.Set<Health>(scene_.Create(""), {});
  int visited = 0;
  scene_.ForEach<Health>([&](Entity, const Health& health) {
    for (int i = 0; i < 100; ++i) {
      scene_.Set<Health>(scene_.Create(""), {.points = 1});
    }
    // The reference is still valid.
    EXPECT_EQ(health.points, 100);
    ++visited;
  });
  EXPECT_EQ(visited, 100);
  EXPECT_EQ(scene_.size(), 100 + 100 * 100);
}

TEST_F(SceneTest, ChangesComponentsByDescription) {
  const Entity entity = scene_.Create("a");
  const StructInfo& health = Type("Health");
  EXPECT_FALSE(scene_.HasComponent(entity, health));
  EXPECT_EQ(scene_.GetComponent(entity, health).status().code(),
            StatusCode::kNotFound);
  EXPECT_EQ(scene_.SetComponent(entity, health, {{"points", 1}}).code(),
            StatusCode::kNotFound);
  EXPECT_EQ(scene_.RemoveComponent(entity, health).code(),
            StatusCode::kNotFound);

  EXPECT_FALSE(scene_.AddComponent(entity, health, {{"points", -1}}).ok());
  EXPECT_FALSE(scene_.HasComponent(entity, health));
  ASSERT_EQ(scene_.AddComponent(entity, health, {{"points", 7}}), OkStatus());
  EXPECT_EQ(scene_.TryGet<Health>(entity)->points, 7);
  EXPECT_EQ(scene_.AddComponent(entity, health).code(),
            StatusCode::kAlreadyExists);
  EXPECT_FALSE(scene_.SetComponent(entity, health, {{"points", 1001}}).ok());
  ASSERT_EQ(scene_.SetComponent(entity, health, {{"note", "x"}}), OkStatus());
  EXPECT_EQ(*scene_.GetComponent(entity, health),
            Json({{"points", 7}, {"note", "x"}}));
  EXPECT_EQ(scene_.RemoveComponent(entity, health), OkStatus());
  EXPECT_FALSE(scene_.HasComponent(entity, health));

  ASSERT_EQ(scene_.AddComponent(entity, Type("Marker")), OkStatus());
  EXPECT_NE(scene_.TryGet<Marker>(entity), nullptr);
  EXPECT_FALSE(scene_.RemoveComponent(entity, Type("Name")).ok());
  EXPECT_FALSE(scene_.RemoveComponent(entity, Type("Transform")).ok());
}

TEST_F(SceneTest, RefusesReferencesToMissingEntities) {
  const Entity a = scene_.Create("a");
  const Entity b = scene_.Create("b");
  const StructInfo& follow = Type("Follow");
  const std::string missing = EntityId::Random().ToString();
  EXPECT_EQ(scene_.AddComponent(a, follow, {{"target", missing}}).message(),
            "Follow: no entity has ID " + missing);
  EXPECT_FALSE(scene_.HasComponent(a, follow));
  ASSERT_EQ(
      scene_.AddComponent(a, follow, {{"target", scene_.Id(b).ToString()}}),
      OkStatus());
  EXPECT_FALSE(
      scene_.SetComponent(a, follow, {{"others", {nullptr, missing}}}).ok());
  EXPECT_THAT(scene_.TryGet<Follow>(a)->others, IsEmpty());
}

using SceneDeathTest = SceneTest;

TEST_F(SceneDeathTest, CatchesMisuse) {
  const Entity entity = scene_.Create("a");
  const Entity gone = scene_.Create("b");
  scene_.Destroy(gone);
  EXPECT_DEATH(scene_.Create("c", gone), "not alive");
  EXPECT_DEATH(scene_.TryGet<Name>(gone), "not alive");
  EXPECT_DEATH(scene_.Edit<Health>(entity, [](Health&) {}), "not have");
  EXPECT_DEATH(scene_.Set<int>(entity, 1), "not registered");
  EXPECT_DEATH(
      scene_.ForEach<Name>([&](Entity e, const Name&) { scene_.Destroy(e); }),
      "not allowed inside ForEach");
}

}  // namespace
}  // namespace moengine
