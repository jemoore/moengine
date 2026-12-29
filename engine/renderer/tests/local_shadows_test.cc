#include "local_shadows.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <random>
#include <vector>

namespace moengine {
namespace {

RenderLocalLight PointAt(const Vec3& position, float range = 5) {
  return {.position = position,
          .intensity = Vec3(1),
          .range = range,
          .cast_shadows = true};
}

RenderLocalLight SpotAt(const Vec3& position, const Vec3& direction,
                        float angle) {
  RenderLocalLight light = PointAt(position);
  light.is_spot = true;
  light.direction = glm::normalize(direction);
  light.outer_angle = angle;
  return light;
}

class LocalShadowsTest : public testing::Test {
 protected:
  LocalShadows Place(const std::vector<RenderLocalLight>& lights) const {
    return PlaceLocalShadows(camera_, 1.5f, lights);
  }
  float Random(float low, float high) {
    return std::uniform_real_distribution<float>(low, high)(random_);
  }
  Vec3 RandomDirection() {
    return glm::normalize(Vec3(Random(-1, 1), Random(-1, 1), Random(-1, 1)));
  }

  // At the origin, looking along -Z.
  RenderCamera camera_;
  std::mt19937 random_{1};  // NOLINT(bugprone-random-generator-seed)
};

TEST_F(LocalShadowsTest, GiveMoreTexelsToWhatLooksLarger) {
  const LocalShadows result = Place({
      SpotAt({0, 0, -5}, {0, -1, 0}, 0.5f),   // The camera is inside.
      SpotAt({0, 0, -30}, {0, -1, 0}, 0.5f),  // 5 / (29.6 * 0.577) = 0.29
      SpotAt({0, 0, -5000}, {0, -1, 0}, 0.5f),
  });
  ASSERT_EQ(result.views.size(), 3);
  EXPECT_EQ(result.left_out, 0);
  const auto size = [&](size_t light) {
    return result.views[result.lights[light]->first_view].size;
  };
  EXPECT_EQ(size(0), kMaxShadowTile);
  EXPECT_EQ(size(1), 512);
  EXPECT_EQ(size(2), kMinShadowTile);
}

TEST_F(LocalShadowsTest, LeaveOutWhatNeedsNone) {
  RenderLocalLight without = PointAt({0, 0, -5});
  without.cast_shadows = false;
  const LocalShadows result = Place({
      without,
      PointAt({0, 0, 20}),                  // Behind the camera.
      PointAt({0, 0, -5}, 0.01f),           // Reaches nothing.
      PointAt({0, 0, 3}),                   // Reaches into the view.
      SpotAt({0, 0, -5}, {0, 0, 1}, 1.5f),  // Too wide for one view.
  });
  ASSERT_EQ(result.lights.size(), 5);
  EXPECT_FALSE(result.lights[0].has_value());
  EXPECT_FALSE(result.lights[1].has_value());
  EXPECT_FALSE(result.lights[2].has_value());
  ASSERT_TRUE(result.lights[3].has_value());
  EXPECT_TRUE(result.lights[3]->is_cube);
  ASSERT_TRUE(result.lights[4].has_value());
  EXPECT_TRUE(result.lights[4]->is_cube);
  EXPECT_EQ(result.views.size(), 12);
  EXPECT_EQ(result.left_out, 0);
}

TEST_F(LocalShadowsTest, NeverOverlap) {
  for (int round = 0; round < 200; ++round) {
    std::vector<RenderLocalLight> lights;
    const int count = round + 1;
    for (int i = 0; i < count; ++i) {
      const Vec3 position(Random(-20, 20), Random(-20, 20), Random(-90, 5));
      lights.push_back(i % 3 == 0 ? PointAt(position, Random(0.1f, 20))
                                  : SpotAt(position, RandomDirection(), 0.6f));
    }
    const LocalShadows result = Place(lights);
    EXPECT_LE(result.views.size(), kMaxLocalShadowViews);
    std::vector<bool> used(size_t{32} * 32);
    for (const LocalShadowView& view : result.views) {
      ASSERT_GE(view.size, kMinShadowTile);
      ASSERT_LE(view.x + view.size, kShadowAtlasSize);
      ASSERT_LE(view.y + view.size, kShadowAtlasSize);
      for (uint32_t y = view.y; y < view.y + view.size; y += kMinShadowTile) {
        for (uint32_t x = view.x; x < view.x + view.size; x += kMinShadowTile) {
          const size_t tile = y / kMinShadowTile * 32 + x / kMinShadowTile;
          ASSERT_FALSE(used[tile]) << round;
          used[tile] = true;
        }
      }
    }
  }
}

TEST_F(LocalShadowsTest, DropTheSmallestIfThereAreTooMany) {
  // 43 cubes are 258 views. Those closest to the camera are the last ones.
  std::vector<RenderLocalLight> lights;
  lights.reserve(43);
  for (int i = 0; i < 43; ++i) {
    lights.push_back(PointAt({0, 0, -100 + 2 * static_cast<float>(i)}));
  }
  const LocalShadows result = Place(lights);
  EXPECT_EQ(result.left_out, 1);
  EXPECT_FALSE(result.lights[0].has_value());
  for (size_t i = 1; i < lights.size(); ++i) {
    EXPECT_TRUE(result.lights[i].has_value()) << i;
  }
}

TEST_F(LocalShadowsTest, SeeEverythingThatTheLightReaches) {
  for (int i = 0; i < 20'000; ++i) {
    RenderLocalLight light = i % 2 == 0 ? PointAt({3, -2, -8}, 7)
                                        : SpotAt({3, -2, -8}, RandomDirection(),
                                                 Random(0.05f, 1.5f));
    light.shadow_bias = Random(0, 10);
    const LocalShadows result = Place({light});
    ASSERT_TRUE(result.lights[0].has_value());
    // Any direction within the cone.
    Vec3 direction = RandomDirection();
    if (light.is_spot) {
      const Vec3 side = glm::normalize(glm::cross(light.direction, direction));
      const float angle = light.outer_angle * Random(0.9f, 1);
      direction = light.direction * std::cos(angle) + side * std::sin(angle);
    }
    // As CubeSide in local_shadow.slang.
    size_t side = 0;
    if (result.lights[0]->is_cube) {
      const Vec3 size = glm::abs(direction);
      const glm::length_t axis = size.x >= size.y && size.x >= size.z ? 0
                                 : size.y >= size.z                   ? 1
                                                                      : 2;
      side = static_cast<size_t>(axis) * 2 + (direction[axis] > 0 ? 0 : 1);
    }
    const LocalShadowView& view =
        result.views[result.lights[0]->first_view + side];
    const float distance = Random(0.05f, 0.99f) * light.range;
    const Vec4 clip = view.view.clip_from_view * view.view.view_from_world *
                      Vec4(light.position + direction * distance, 1);
    ASSERT_GT(clip.w, 0);
    const Vec3 place = Vec3(clip) / clip.w;
    // Room for the blur and the bias.
    const float texel = 2 / static_cast<float>(view.size);
    const float limit =
        1 - std::max(0.01f, 1.5f * texel) - (light.shadow_bias + 1) * texel;
    ASSERT_LT(std::abs(place.x), limit) << i;
    ASSERT_LT(std::abs(place.y), limit) << i;
    ASSERT_GT(place.z, 0);
    ASSERT_LT(place.z, 1);
    // The depth is as the shader expects.
    const float end = view.depth_scale / light.range;
    EXPECT_NEAR(place.z, view.depth_scale / clip.w - end, 1e-4f);
  }
}

}  // namespace
}  // namespace moengine
