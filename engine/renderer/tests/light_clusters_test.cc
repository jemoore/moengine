#include "light_clusters.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <random>
#include <vector>

namespace moengine {
namespace {

constexpr float kAspect = 1.5f;

class LightClustersTest : public testing::Test {
 protected:
  float Random(float low, float high) {
    return std::uniform_real_distribution<float>(low, high)(random_);
  }
  Vec3 RandomDirection() {
    return glm::normalize(Vec3(Random(-1, 1), Random(-1, 1), Random(-1, 1)));
  }

  // As FindCluster in scene.slang. The point must be in the picture.
  size_t ClusterOf(const RenderCamera& camera, const Vec3& point) const {
    const Vec4 view = camera.view_from_world * Vec4(point, 1);
    const Vec4 clip = camera.ClipFromView(kAspect) * view;
    const Vec2 place(clip.x / clip.w * 0.5f + 0.5f,
                     0.5f - clip.y / clip.w * 0.5f);
    const float share = std::log2(std::max(-view.z, 1e-6f) / kFirstSlice) /
                        std::log2(kLastSlice / kFirstSlice);
    const float slice =
        std::clamp(std::floor(share * (kClusterSlices - 2)) + 1, 0.0f,
                   static_cast<float>(kClusterSlices - 1));
    const auto column = std::min(
        static_cast<uint32_t>(place.x * kClusterColumns), kClusterColumns - 1);
    const auto row = std::min(static_cast<uint32_t>(place.y * kClusterRows),
                              kClusterRows - 1);
    return (static_cast<size_t>(slice) * kClusterRows + row) * kClusterColumns +
           column;
  }
  static bool Has(const LightClusters& clusters, size_t cluster, size_t light) {
    return (clusters.masks[cluster * clusters.words + light / 32] >>
                (light % 32) &
            1) != 0;
  }
  static bool Reaches(const RenderLocalLight& light, const Vec3& point) {
    const Vec3 offset = point - light.position;
    const float distance = glm::length(offset);
    return distance < light.range &&
           (!light.is_spot || glm::dot(offset, light.direction) >
                                  distance * std::cos(light.outer_angle));
  }

  std::mt19937 random_{1};  // NOLINT(bugprone-random-generator-seed)
};

TEST_F(LightClustersTest, HoldEveryLightThatReachesAPoint) {
  size_t reached = 0;
  for (int round = 0; round < 60; ++round) {
    RenderCamera camera{
        .view_from_world = glm::inverse(ComposeTrs(
            {.position = {Random(-9, 9), Random(-9, 9), Random(-9, 9)},
             .rotation = QuatFromEulerDegrees(
                 {Random(-90, 90), Random(0, 360), Random(0, 360)})})),
        .settings = {.fov = Random(0.2f, 2.5f)}};
    if (round % 3 == 0) {
      camera.settings.projection = Projection::kOrthographic;
      camera.settings.ortho_size = Random(1, 30);
    }
    std::vector<RenderLocalLight> lights;
    for (int i = 0; i < 100; ++i) {
      // Around the camera, and some far away.
      const float spread = i % 10 == 0 ? 700.0f : 20.0f;
      lights.push_back({.position = RandomDirection() * Random(0, spread),
                        .range = Random(0.05f, spread / 2),
                        .is_spot = i % 2 == 0,
                        .direction = RandomDirection(),
                        .outer_angle = Random(0.02f, 1.57f)});
    }
    const LightClusters clusters = BuildLightClusters(camera, kAspect, lights);
    ASSERT_EQ(clusters.words, 4);
    const Mat4 clip_from_world =
        camera.ClipFromView(kAspect) * camera.view_from_world;
    for (int i = 0; i < 20'000; ++i) {
      // Often near the tip or the rim of a cone.
      const auto light = static_cast<size_t>(Random(0, 99.9f));
      const Vec3 point = lights[light].position +
                         RandomDirection() * lights[light].range *
                             std::pow(Random(0, 1), i % 2 == 0 ? 1.0f : 4.0f);
      const Vec4 clip = clip_from_world * Vec4(point, 1);
      if (clip.w <= 0 || std::abs(clip.x) >= clip.w ||
          std::abs(clip.y) >= clip.w || clip.z <= 0 || clip.z >= clip.w) {
        continue;
      }
      const size_t cluster = ClusterOf(camera, point);
      for (size_t other = 0; other < lights.size(); ++other) {
        if (!Reaches(lights[other], point)) continue;
        ++reached;
        ASSERT_TRUE(Has(clusters, cluster, other))
            << "round " << round << ", light " << other;
      }
    }
  }
  EXPECT_GT(reached, 100'000);  // Otherwise this shows nothing.
}

TEST_F(LightClustersTest, HoldFewOthers) {
  // Small lights in a large view: most clusters must be empty.
  const RenderCamera camera;
  std::vector<RenderLocalLight> lights;
  lights.reserve(64);
  for (int i = 0; i < 64; ++i) {
    lights.push_back(
        {.position = {Random(-15, 15), Random(-10, 10), Random(-40, -5)},
         .range = 2});
  }
  const auto count = [&] {
    size_t bits = 0;
    for (const uint32_t mask :
         BuildLightClusters(camera, kAspect, lights).masks) {
      bits += static_cast<size_t>(std::popcount(mask));
    }
    return static_cast<float>(bits) / static_cast<float>(lights.size());
  };
  const float points = count();
  EXPECT_LT(points, 60);  // Of 3456.
  for (RenderLocalLight& light : lights) {
    light.is_spot = true;
    light.outer_angle = 0.3f;
  }
  EXPECT_LT(count(), points / 2);
  // Behind the camera.
  for (RenderLocalLight& light : lights) light.position.z = 5;
  EXPECT_EQ(count(), 0);
}

TEST_F(LightClustersTest, WorkWithoutLights) {
  const LightClusters clusters = BuildLightClusters({}, kAspect, {});
  EXPECT_EQ(clusters.words, 0);
  EXPECT_TRUE(clusters.masks.empty());
}

}  // namespace
}  // namespace moengine
