#include "moengine/scene/entity_snapshot.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "moengine/scene/prefab.h"
#include "moengine/scene/scene_file.h"
#include "test_components.h"

namespace moengine {
namespace {

using testing::ElementsAre;

class EntitySnapshotTest : public testing::Test {
 protected:
  EntitySnapshotTest() {
    RegisterTestComponents(components_);
    // A prefab with a root and an arm, which follow each other.
    Scene source(components_);
    const Entity root = source.Create("robot");
    const Entity arm = source.Create("arm", root);
    source.Create("hand", arm);
    source.Set(root, Follow{.target = source.Id(arm)});
    source.Set(arm, Follow{.target = source.Id(root)});
    prefab_text_ = *WritePrefab(source);
    scene_ = std::make_unique<Scene>(components_);
  }

  Entity AddRobot(const char* name, Entity parent = kNullEntity) {
    const AssetRef asset = {.id = robot_, .path = "robot"};
    return *scene_->Instantiate(*library_.Load(asset), asset,
                                EntityId::Random(), name, parent);
  }

  static std::string Text(const Scene& scene) { return *WriteScene(scene); }
  std::string Text() const { return Text(*scene_); }

  std::vector<std::string> Names(std::span<const Entity> entities) const {
    std::vector<std::string> names;
    for (const Entity entity : entities) {
      names.push_back(scene_->TryGet<Name>(entity)->name);
    }
    return names;
  }

  ComponentRegistry components_;
  std::string prefab_text_;
  const AssetId robot_ = AssetId::Random();
  PrefabLibrary library_{
      components_, [this](const AssetRef& asset) -> StatusOr<std::string> {
        if (asset.id == robot_) return prefab_text_;
        return Status(StatusCode::kNotFound, "no such prefab");
      }};
  std::unique_ptr<Scene> scene_;
};

TEST_F(EntitySnapshotTest, RestoresExactlyWhatWasDestroyed) {
  scene_->Create("first");
  const Entity house = scene_->Create("house");
  scene_->Create("last");
  scene_->Set(house, Name{.name = "house", .tags = {"big", "old"}});
  scene_->Set(house, Transform{.position = {1, 2, 3}});
  scene_->Set(house, Health{.points = 7, .note = "leaks"});
  scene_->SetUnknown(house, {{"Smell", {.version = 3, .data = {{"x", 1}}}}});
  const Entity door = scene_->Create("door", house);
  scene_->Create("window", house);
  scene_->Set(door, Follow{.target = scene_->Id(house)});
  const Entity robot = AddRobot("guard", house);
  const Entity arm = scene_->Children(robot)[0];
  scene_->Set(arm, Health{.points = 1});      // An override.
  scene_->Destroy(scene_->Children(arm)[0]);  // A removed part.
  scene_->Create("flag", arm);                // Added below a part.

  const std::string before = Text();
  const EntityId id = scene_->Id(house);
  const EntitySnapshot snapshot = scene_->Capture(house);
  EXPECT_EQ(snapshot.size(), 6u);
  EXPECT_EQ(snapshot.root_id(), id);
  EXPECT_EQ(scene_->SiblingIndex(house), 1u);
  scene_->Destroy(house);
  EXPECT_EQ(scene_->size(), 2u);

  // More than once, since undo and redo alternate.
  for (int i = 0; i < 2; ++i) {
    const auto restored = scene_->Restore(snapshot, kNullEntity, 1);
    ASSERT_EQ(restored.status(), OkStatus());
    EXPECT_EQ(scene_->Id(*restored), id);
    EXPECT_EQ(Text(), before);
    EXPECT_EQ(scene_->WorldMatrix(*restored)[3], Vec4(1, 2, 3, 1));
    scene_->Destroy(*restored);
  }
}

TEST_F(EntitySnapshotTest, RestoresAPartOfAnInstance) {
  const Entity robot = AddRobot("robot");
  const Entity arm = scene_->Children(robot)[0];
  const std::string before = Text();
  const EntitySnapshot snapshot = scene_->Capture(arm);
  scene_->Destroy(arm);
  EXPECT_NE(Text(), before);
  ASSERT_EQ(scene_->Restore(snapshot, robot, 0).status(), OkStatus());
  EXPECT_EQ(Text(), before);
}

TEST_F(EntitySnapshotTest, KeepsWhatBelongsToAMissingPart) {
  const Entity robot = AddRobot("robot");
  const Entity arm = scene_->Children(robot)[0];
  scene_->Create("flag", arm);
  const std::string text = Text();
  // The prefab loses its arm.
  Scene smaller(components_);
  smaller.Create("robot");
  prefab_text_ = *WritePrefab(smaller);
  library_.Clear();
  LoadedScene loaded = *ParseScene(components_, text, &library_);
  const std::string before = Text(*loaded.scene);
  EXPECT_THAT(before, testing::HasSubstr("parent_in_prefab"));

  const Entity root = loaded.scene->Roots()[0];
  const EntitySnapshot snapshot = loaded.scene->Capture(root);
  loaded.scene->Destroy(root);
  ASSERT_EQ(loaded.scene->Restore(snapshot, kNullEntity).status(), OkStatus());
  EXPECT_EQ(Text(*loaded.scene), before);
}

TEST_F(EntitySnapshotTest, AddsNothingIfAnIdIsInUse) {
  const Entity parent = scene_->Create("parent");
  scene_->Create("child", parent);
  const EntitySnapshot snapshot = scene_->Capture(parent);
  const std::string before = Text();
  EXPECT_EQ(scene_->Restore(snapshot, kNullEntity).status().code(),
            StatusCode::kAlreadyExists);
  EXPECT_EQ(Text(), before);
}

TEST_F(EntitySnapshotTest, CopiesReferToEachOther) {
  const Entity outside = scene_->Create("outside");
  const Entity car = scene_->Create("car");
  const Entity wheel = scene_->Create("wheel", car);
  scene_->Set(car, Follow{.target = scene_->Id(wheel),
                          .others = {scene_->Id(outside), scene_->Id(car)}});
  const auto copy =
      scene_->Restore(scene_->Capture(car).WithNewIds(), kNullEntity);
  ASSERT_EQ(copy.status(), OkStatus());
  EXPECT_NE(scene_->Id(*copy), scene_->Id(car));
  const Entity copied_wheel = scene_->Children(*copy)[0];
  const Follow& follow = *scene_->TryGet<Follow>(*copy);
  EXPECT_EQ(follow.target, scene_->Id(copied_wheel));
  EXPECT_THAT(follow.others,
              ElementsAre(scene_->Id(outside), scene_->Id(*copy)));
  EXPECT_EQ(scene_->TryGet<Follow>(car)->target, scene_->Id(wheel));
}

TEST_F(EntitySnapshotTest, CopiesOfInstancesAreInstances) {
  const Entity robot = AddRobot("robot");
  const Entity arm = scene_->Children(robot)[0];
  scene_->Set(arm, Health{.points = 3});
  const auto copy =
      scene_->Restore(scene_->Capture(robot).WithNewIds(), kNullEntity);
  ASSERT_EQ(copy.status(), OkStatus());
  const Entity copied_arm = scene_->Children(*copy)[0];
  ASSERT_NE(scene_->TryGetInstance(*copy), nullptr);
  EXPECT_EQ(scene_->FindMember(*copy, scene_->TryGetMember(arm)->source),
            copied_arm);

  // Saved as an instance with one override, and loaded as the same.
  const std::string text = Text();
  const LoadedScene loaded = *ParseScene(components_, text, &library_);
  EXPECT_THAT(loaded.warnings, testing::IsEmpty());
  EXPECT_EQ(Text(*loaded.scene), text);
  EXPECT_EQ(loaded.scene->size(), 6u);
}

TEST_F(EntitySnapshotTest, CopiesOfPartsAreOrdinaryEntities) {
  const Entity robot = AddRobot("robot");
  const Entity arm = scene_->Children(robot)[0];
  const auto copy = scene_->Restore(scene_->Capture(arm).WithNewIds(), robot);
  ASSERT_EQ(copy.status(), OkStatus());
  EXPECT_EQ(scene_->TryGetMember(*copy), nullptr);
  EXPECT_EQ(scene_->TryGetMember(scene_->Children(*copy)[0]), nullptr);
  EXPECT_NE(scene_->TryGetMember(arm), nullptr);
}

TEST_F(EntitySnapshotTest, PutsComponents) {
  const StructInfo& health = *components_.types().Find<Health>();
  const Entity entity = scene_->Create("entity");
  const Health value = {.points = 5};
  scene_->PutComponent(entity, health, &value);  // Adds.
  EXPECT_EQ(scene_->TryGet<Health>(entity)->points, 5);
  const Health other = {.points = 6};
  const uint64_t version = scene_->version();
  scene_->PutComponent(entity, health, &other);  // Replaces.
  EXPECT_EQ(scene_->TryGet<Health>(entity)->points, 6);
  EXPECT_NE(scene_->version(), version);
  scene_->PutComponent(entity, health, nullptr);
  EXPECT_EQ(scene_->TryGet<Health>(entity), nullptr);

  // The cached position of a child is updated as well.
  const Entity child = scene_->Create("child", entity);
  EXPECT_EQ(scene_->WorldMatrix(child)[3], Vec4(0, 0, 0, 1));
  const Transform moved = {.position = {0, 4, 0}};
  scene_->PutComponent(entity, *components_.types().Find<Transform>(), &moved);
  EXPECT_EQ(scene_->WorldMatrix(child)[3], Vec4(0, 4, 0, 1));
}

TEST_F(EntitySnapshotTest, SetParentTakesAnIndex) {
  const Entity a = scene_->Create("a");
  scene_->Create("b");
  const Entity c = scene_->Create("c");
  const auto move = [&](Entity entity, Entity parent, size_t index) {
    EXPECT_EQ(scene_->SetParent(entity, parent, Scene::Keep::kLocal, index),
              OkStatus());
  };
  move(c, kNullEntity, 0);
  EXPECT_THAT(Names(scene_->Roots()), ElementsAre("c", "a", "b"));
  move(c, kNullEntity, 1);
  EXPECT_THAT(Names(scene_->Roots()), ElementsAre("a", "c", "b"));
  move(a, kNullEntity, 100);
  EXPECT_THAT(Names(scene_->Roots()), ElementsAre("c", "b", "a"));
  scene_->Create("d", c);
  move(a, c, 0);
  EXPECT_THAT(Names(scene_->Children(c)), ElementsAre("a", "d"));
  EXPECT_EQ(scene_->SiblingIndex(a), 0u);
}

}  // namespace
}  // namespace moengine
