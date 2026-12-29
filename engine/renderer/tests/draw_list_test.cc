#include "draw_list.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <map>
#include <random>
#include <vector>

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::IsEmpty;
using testing::UnorderedElementsAre;

Aabb UnitBox() { return {.min = Vec3(-0.5f), .max = Vec3(0.5f)}; }

class FakeSource : public DrawSource {
 public:
  AssetId AddMesh(std::vector<Submesh> submeshes) {
    const AssetId id = AssetId::Random();
    meshes_[id] = {static_cast<uint32_t>(meshes_.size()), std::move(submeshes)};
    return id;
  }
  AssetId AddMaterial(AlphaMode alpha_mode, bool double_sided = false) {
    const AssetId id = AssetId::Random();
    materials_[id] = {.index = static_cast<uint32_t>(materials_.size()) + 1,
                      .alpha_mode = alpha_mode,
                      .double_sided = double_sided};
    return id;
  }

  DrawMesh FindMesh(const AssetId& id) override {
    const auto it = meshes_.find(id);
    if (it == meshes_.end()) return {};
    return {.index = it->second.first,
            .submeshes = it->second.second,
            .vertices = vertices_[id],
            .indices = indices_[id]};
  }
  void SetBuffers(const AssetId& id, nvrhi::IBuffer* vertices,
                  nvrhi::IBuffer* indices) {
    vertices_[id] = vertices;
    indices_[id] = indices;
  }
  DrawMaterial FindMaterial(const AssetId& id) override {
    const auto it = materials_.find(id);
    return it == materials_.end() ? DrawMaterial() : it->second;
  }

 private:
  std::map<AssetId, std::pair<uint32_t, std::vector<Submesh>>> meshes_;
  std::map<AssetId, DrawMaterial> materials_;
  std::map<AssetId, nvrhi::IBuffer*> vertices_;
  std::map<AssetId, nvrhi::IBuffer*> indices_;
};

RenderObject ObjectAt(const Vec3& position, const AssetId& mesh,
                      std::vector<AssetId> materials = {}) {
  return {.mesh = mesh,
          .materials = std::move(materials),
          .world_from_object = ComposeTrs({.position = position})};
}

class DrawListTest : public testing::Test {
 protected:
  // From the origin along -Z, 90 degrees wide and high.
  DrawList Build(const std::vector<RenderObject>& objects) {
    return BuildDrawList(
        objects,
        {.clip_from_view = PerspectiveReversedZ(glm::radians(90.0f), 1, 0.1f)},
        source_);
  }

  FakeSource source_;
  const AssetId box_ =
      source_.AddMesh({{.index_count = 36, .bounds = UnitBox()}});
};

TEST_F(DrawListTest, LeavesOutWhatIsNotVisible) {
  const DrawList list = Build({
      ObjectAt({0, 0, -5}, box_),               // 0: ahead.
      ObjectAt({0, 0, 5}, box_),                // Behind.
      ObjectAt({5.4f, 0, -5}, box_),            // 2: reaches into the view.
      ObjectAt({7, 0, -5}, box_),               // Right.
      ObjectAt({-7, 0, -5}, box_),              // Left.
      ObjectAt({0, 7, -5}, box_),               // Above.
      ObjectAt({0, -7, -5}, box_),              // Below.
      ObjectAt({0, 0, 0}, box_),                // 7: around the camera.
      ObjectAt({0, 0, -1e6f}, box_),            // 8: there is no far limit.
      ObjectAt({0, 0, -5}, AssetId::Random()),  // Not loaded.
  });
  EXPECT_THAT(list.instances, UnorderedElementsAre(0, 2, 7, 8));
  EXPECT_THAT(list.blended, IsEmpty());
}

TEST_F(DrawListTest, NeverLeavesOutAVisiblePoint) {
  std::mt19937 random(1);  // NOLINT(bugprone-random-generator-seed)
  std::uniform_real_distribution<float> unit(-1, 1);
  const auto vector = [&] {
    return Vec3(unit(random), unit(random), unit(random));
  };
  const Mat4 projections[] = {PerspectiveReversedZ(1, 1.5f, 0.1f),
                              OrthographicReversedZ(3, 1.5f, 0.1f, 20)};
  int visible = 0;
  int hidden = 0;
  for (int i = 0; i < 20'000; ++i) {
    const Mat4 clip_from_box =
        projections[i % 2] *
        ComposeTrs({.position = vector() * 12.0f,
                    .rotation = QuatFromEulerDegrees(vector() * 180.0f),
                    .scale = vector() * 3.0f});
    Aabb box;
    box.Include(vector());
    box.Include(vector());
    const Vec3 point = glm::mix(box.min, box.max, (vector() + 1.0f) * 0.5f);
    const Vec4 clip = clip_from_box * Vec4(point, 1);
    const bool inside = std::abs(clip.x) < clip.w &&
                        std::abs(clip.y) < clip.w && clip.z > 0 &&
                        clip.z < clip.w;
    const bool result = MayBeVisible(box, clip_from_box);
    if (inside) {
      ASSERT_TRUE(result) << i;
    }
    visible += inside ? 1 : 0;
    hidden += result ? 0 : 1;
  }
  // Otherwise the test shows nothing.
  EXPECT_GT(visible, 1'000);
  EXPECT_GT(hidden, 5'000);
}

TEST_F(DrawListTest, JoinsEqualObjects) {
  const AssetId red = source_.AddMaterial(AlphaMode::kOpaque);
  const AssetId blue = source_.AddMaterial(AlphaMode::kOpaque);
  const DrawList list = Build({
      ObjectAt({0, 0, -5}, box_, {red}),
      ObjectAt({1, 0, -5}, box_, {blue}),
      ObjectAt({2, 0, -5}, box_, {red}),
      ObjectAt({3, 0, -5}, box_, {blue}),
  });
  ASSERT_EQ(list.opaque.size(), 2);
  EXPECT_EQ(list.opaque[0].instance_count, 2);
  EXPECT_EQ(list.opaque[0].index_count, 36);
  EXPECT_EQ(list.opaque[1].first_instance, 2);
  EXPECT_EQ(list.opaque[1].instance_count, 2);
  EXPECT_THAT(list.instances, ElementsAre(0, 2, 1, 3));
}

TEST_F(DrawListTest, BatchesHaveTheBuffersToDrawFrom) {
  // Only compared, never used.
  std::array<char, 4> memory = {};
  const auto buffer = [&](size_t i) {
    return reinterpret_cast<nvrhi::IBuffer*>(&memory.at(i));
  };
  const AssetId other =
      source_.AddMesh({{.index_count = 3, .bounds = UnitBox()}});
  source_.SetBuffers(box_, buffer(0), buffer(1));
  source_.SetBuffers(other, buffer(2), buffer(3));
  const std::vector<RenderObject> objects = {ObjectAt({0, 0, -5}, box_),
                                             ObjectAt({0, 0, -5}, other)};
  const DrawView view = {
      .clip_from_view = PerspectiveReversedZ(glm::radians(90.0f), 1, 0.1f)};
  for (const DrawList& list : {BuildDrawList(objects, view, source_),
                               BuildShadowList(objects, view, source_)}) {
    ASSERT_EQ(list.opaque.size(), 2);
    EXPECT_EQ(list.opaque[0].vertices, buffer(0));
    EXPECT_EQ(list.opaque[0].indices, buffer(1));
    EXPECT_EQ(list.opaque[1].vertices, buffer(2));
    EXPECT_EQ(list.opaque[1].indices, buffer(3));
  }
}

TEST_F(DrawListTest, SeparatesWhatNeedsAnotherState) {
  const AssetId masked = source_.AddMaterial(AlphaMode::kMask);
  const AssetId both_sides = source_.AddMaterial(AlphaMode::kOpaque, true);
  RenderObject mirrored = ObjectAt({0, 0, -5}, box_);
  mirrored.world_from_object =
      ComposeTrs({.position = {0, 0, -5}, .scale = {1, -1, 1}});
  RenderObject turned = mirrored;  // Two negative scales are a rotation.
  turned.world_from_object =
      ComposeTrs({.position = {0, 0, -5}, .scale = {-1, -1, 1}});
  const DrawList list = Build({ObjectAt({0, 0, -5}, box_, {masked}), mirrored,
                               ObjectAt({0, 0, -5}, box_, {both_sides}),
                               ObjectAt({0, 0, -5}, box_), turned});
  ASSERT_EQ(list.opaque.size(), 4);
  EXPECT_THAT(list.instances, ElementsAre(3, 4, 1, 2, 0));
  EXPECT_FALSE(list.opaque[0].mirrored);
  EXPECT_TRUE(list.opaque[1].mirrored);
  EXPECT_TRUE(list.opaque[2].double_sided);
  EXPECT_EQ(list.opaque[3].alpha_mode, AlphaMode::kMask);
}

TEST_F(DrawListTest, DrawsBlendedFromBackToFront) {
  const AssetId glass = source_.AddMaterial(AlphaMode::kBlend);
  const AssetId water = source_.AddMaterial(AlphaMode::kBlend);
  const DrawList list = Build({
      ObjectAt({0, 0, -5}, box_, {glass}),
      ObjectAt({0, 0, -9}, box_, {glass}),
      ObjectAt({0, 0, -7}, box_, {water}),
      ObjectAt({0, 0, -8}, box_, {glass}),
      ObjectAt({0, 0, -6}, box_),
  });
  EXPECT_THAT(list.instances, ElementsAre(4, 1, 3, 2, 0));
  EXPECT_EQ(list.opaque.size(), 1);
  // Equal neighbors are joined, but the order stays.
  ASSERT_EQ(list.blended.size(), 3);
  EXPECT_EQ(list.blended[0].first_instance, 1);
  EXPECT_EQ(list.blended[0].instance_count, 2);
}

TEST_F(DrawListTest, ChoosesMaterialsBySlot) {
  const AssetId red = source_.AddMaterial(AlphaMode::kOpaque);
  const AssetId glass = source_.AddMaterial(AlphaMode::kBlend);
  Aabb far_right = UnitBox();
  far_right.min.x += 100;
  far_right.max.x += 100;
  const AssetId mesh = source_.AddMesh(
      {{.index_count = 3, .material_slot = 1, .bounds = UnitBox()},
       {.first_index = 3, .index_count = 6, .bounds = UnitBox()},
       {.first_index = 9,
        .index_count = 9,
        .material_slot = 7,
        .bounds = UnitBox()},
       {.first_index = 18, .index_count = 12, .bounds = far_right}});
  const DrawList list = Build({ObjectAt({0, 0, -5}, mesh, {red, glass})});
  ASSERT_EQ(list.opaque.size(), 2);
  EXPECT_EQ(list.opaque[0].material, 0);  // No material for slot 7.
  EXPECT_EQ(list.opaque[0].first_index, 9);
  EXPECT_EQ(list.opaque[1].material, 1);
  EXPECT_EQ(list.opaque[1].first_index, 3);
  ASSERT_EQ(list.blended.size(), 1);
  EXPECT_EQ(list.blended[0].material, 2);
}

TEST_F(DrawListTest, NothingIsCloserThanTheNearPlane) {
  const Mat4 projection = OrthographicReversedZ(1, 1, 2, 10);
  const auto visible = [&](float z) {
    return MayBeVisible(UnitBox(),
                        projection * ComposeTrs({.position = {0, 0, z}}));
  };
  EXPECT_FALSE(visible(-1.4f));
  EXPECT_TRUE(visible(-1.6f));
  EXPECT_TRUE(visible(-10.4f));
  EXPECT_FALSE(visible(-10.6f));
}

TEST_F(DrawListTest, SurvivesExtremeTransforms) {
  // Two of these add up to infinity, and the difference is not a number.
  Aabb box = UnitBox();
  box.Include(Vec3(3));
  const AssetId mesh = source_.AddMesh({{.index_count = 3, .bounds = box}});
  const AssetId glass = source_.AddMaterial(AlphaMode::kBlend);
  std::vector<RenderObject> objects;
  for (int i = 0; i < 40; ++i) {
    objects.push_back(ObjectAt({0, 0, -5}, mesh, {glass}));
    if (i % 2 == 0) {
      objects.back().world_from_object = Mat4(3e38f);
      objects.back().world_from_object[1][2] = 3e38f;
      objects.back().world_from_object[0][2] = -3e38f;
    }
  }
  const DrawList list = Build(objects);
  EXPECT_EQ(list.instances.size(), 20);
  EXPECT_THAT(list.instances, testing::Each(testing::ResultOf(
                                  [](uint32_t i) { return i % 2; }, 1)));
}

TEST_F(DrawListTest, ShadowsIgnoreWhatDoesNotAffectDepth) {
  const AssetId red = source_.AddMaterial(AlphaMode::kOpaque);
  const AssetId blue = source_.AddMaterial(AlphaMode::kOpaque, true);
  const AssetId fence = source_.AddMaterial(AlphaMode::kMask);
  const AssetId glass = source_.AddMaterial(AlphaMode::kBlend);
  std::vector<RenderObject> objects = {
      ObjectAt({0, 0, -5}, box_, {red}),   ObjectAt({0, 0, -6}, box_, {glass}),
      ObjectAt({0, 0, -7}, box_, {fence}), ObjectAt({0, 0, -8}, box_, {blue}),
      ObjectAt({0, 0, -9}, box_, {red}),   ObjectAt({0, 0, 5}, box_, {red}),
      ObjectAt({0, 0, -4}, box_, {red})};
  objects[4].world_from_object *= Mat4(Mat3(-1));  // Mirrored.
  objects[6].cast_shadows = false;
  const DrawList list = BuildShadowList(
      objects,
      {.clip_from_view = PerspectiveReversedZ(glm::radians(90.0f), 1, 0.1f)},
      source_);
  EXPECT_THAT(list.blended, IsEmpty());
  ASSERT_EQ(list.opaque.size(), 2);
  EXPECT_THAT(list.instances, ElementsAre(0, 3, 4, 2));
  EXPECT_EQ(list.opaque[0].instance_count, 3);
  EXPECT_EQ(list.opaque[1].alpha_mode, AlphaMode::kMask);
  EXPECT_EQ(list.opaque[1].material, source_.FindMaterial(fence).index);
}

}  // namespace
}  // namespace moengine
