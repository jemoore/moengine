// What the inspector shows about instances of prefabs.

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <string>

#include "moengine/renderer/components.h"
#include "moengine/scene/components.h"
#include "ui_test.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::IsEmpty;

// Two instances of a prefab: a lamp with a bulb, which has a light.
class InspectorPrefabTest : public EditorUiTest {
 protected:
  void SetUp() override {
    EditorUiTest::SetUp();
    const EntityId lamp = Create("lamp");
    const EntityId bulb = Create("bulb", lamp);
    Run("component.add", {{"entity", bulb.ToString()},
                          {"component", "PointLight"},
                          {"fields", {{"range", 5}}}});
    Run("prefab.create",
        {{"entity", lamp.ToString()}, {"path", "prefabs/lamp.prefab.json"}});
    Run("prefab.instantiate",
        {{"prefab", "prefabs/lamp.prefab.json"}, {"name", "second"}});
    Frames(2);
  }

  Entity Root(size_t index) { return scene().Roots()[index]; }
  Entity Bulb(size_t index) { return scene().Children(Root(index))[0]; }
  float Range(size_t index) {
    return scene().TryGet<PointLight>(Bulb(index))->range;
  }
  void Select(Entity entity) {
    ui_.parts().selection.Set(scene().Id(entity));
    Frames(2);
  }
  void SetRange(size_t index, float range) {
    Run("component.set", {{"entity", scene().Id(Bulb(index)).ToString()},
                          {"component", "PointLight"},
                          {"fields", {{"range", range}}}});
    Frames(2);
  }
  std::string Error() { return ui_.parts().commands.error(); }
};

TEST_F(InspectorPrefabTest, RevertsFields) {
  Select(Bulb(0));
  EXPECT_FALSE(IsShown("Revert range"));
  SetRange(0, 7);
  EXPECT_FALSE(IsShown("Revert intensity"));
  Click("Revert range");
  EXPECT_EQ(Range(0), 5);
  EXPECT_FALSE(IsShown("Revert range"));
  // One step.
  Run("edit.undo", Json::object());
  EXPECT_EQ(Range(0), 7);
}

TEST_F(InspectorPrefabTest, RevertsAllSelected) {
  SetRange(0, 7);
  SetRange(1, 8);
  // One that comes from no prefab stays as it is.
  const EntityId other = Create("other");
  Run("component.add", {{"entity", other.ToString()},
                        {"component", "PointLight"},
                        {"fields", {{"range", 9}}}});
  Select(At(other));
  EXPECT_FALSE(IsShown("Revert range"));
  EXPECT_FALSE(IsShown("Unpack"));
  ui_.parts().selection.Toggle(scene().Id(Bulb(1)));
  ui_.parts().selection.Toggle(scene().Id(Bulb(0)));
  Frames(2);
  Click("Revert range");
  EXPECT_THAT(Error(), IsEmpty());
  EXPECT_EQ(Range(0), 5);
  EXPECT_EQ(Range(1), 5);
  EXPECT_EQ(scene().TryGet<PointLight>(At(other))->range, 9);
}

TEST_F(InspectorPrefabTest, KnowsWhatIsOfTheInstance) {
  const std::string id = scene().Id(Root(1)).ToString();
  Run("component.set",
      {{"entity", id},
       {"component", "Transform"},
       {"fields", {{"position", {1, 2, 3}}, {"scale", {2, 2, 2}}}}});
  Run("entity.update", {{"entity", id}, {"tags", {"a"}}});
  Select(Root(1));
  EXPECT_FALSE(IsShown("Revert name"));
  EXPECT_FALSE(IsShown("Revert position"));
  Click("Revert scale");
  Click("Revert tags");
  EXPECT_THAT(Error(), IsEmpty());
  EXPECT_EQ(scene().TryGet<Transform>(Root(1))->position, Vec3(1, 2, 3));
  EXPECT_EQ(scene().TryGet<Transform>(Root(1))->scale, Vec3(1));
  EXPECT_THAT(scene().TryGet<Name>(Root(1))->tags, IsEmpty());
  // For a part, the prefab says where it is.
  Run("component.set", {{"entity", scene().Id(Bulb(1)).ToString()},
                        {"component", "Transform"},
                        {"fields", {{"position", {0, 1, 0}}}}});
  Select(Bulb(1));
  Click("Revert position");
  EXPECT_EQ(scene().TryGet<Transform>(Bulb(1))->position, Vec3(0));
}

TEST_F(InspectorPrefabTest, RestoresComponents) {
  Run("component.remove", {{"entity", scene().Id(Bulb(0)).ToString()},
                           {"component", "PointLight"}});
  Select(Bulb(0));
  Click("Restore PointLight");
  EXPECT_EQ(Range(0), 5);
  EXPECT_FALSE(IsShown("Restore PointLight"));
}

TEST_F(InspectorPrefabTest, AppliesRevertsAndUnpacks) {
  SetRange(0, 7);
  // Also from a part.
  Select(Bulb(0));
  Click("Apply all");
  EXPECT_THAT(Error(), IsEmpty());
  EXPECT_EQ(Range(1), 7);
  SetRange(1, 8);
  Select(Root(1));
  Click("Revert all");
  EXPECT_EQ(Range(1), 7);
  Click("Unpack");
  EXPECT_FALSE(scene().TryGetInstance(Root(1)));
  EXPECT_TRUE(scene().TryGetInstance(Root(0)));
  EXPECT_FALSE(IsShown("Unpack"));
}

}  // namespace
}  // namespace moengine
