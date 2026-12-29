#include "shadow_cascades.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <random>

namespace moengine {
namespace {

RenderCamera CameraAt(const Vec3& position, const Vec3& euler,
                      const Camera& settings = {}) {
  return {.view_from_world = glm::inverse(ComposeTrs(
              {.position = position, .rotation = QuatFromEulerDegrees(euler)})),
          .settings = settings};
}

// Where a cascade sees a point: x and y in texels from the middle, z as depth.
glm::dvec3 Project(const ShadowCascade& cascade, const Vec3& point) {
  const glm::dvec4 clip =
      glm::dmat4(cascade.view.clip_from_view) *
      (glm::dmat4(cascade.view.view_from_world) * glm::dvec4(point, 1));
  return {clip.x * kShadowMapSize / 2, clip.y * kShadowMapSize / 2, clip.z};
}

class ShadowCascadesTest : public testing::Test {
 protected:
  float Random(float low, float high) {
    return std::uniform_real_distribution<float>(low, high)(random_);
  }

  std::mt19937 random_{1};  // NOLINT(bugprone-random-generator-seed)
  const RenderDirectionalLight light_{.direction =
                                          glm::normalize(Vec3(-1, -2, 0.5f))};
};

TEST_F(ShadowCascadesTest, CoverEverythingThatIsVisible) {
  const Camera cameras[] = {
      {},
      {.fov = 2.5f, .near_plane = 1},
      {.projection = Projection::kOrthographic, .ortho_size = 20}};
  constexpr float kAspect = 1.7f;
  // Shadows look this many texels to each side.
  constexpr double kNeeded = kShadowMapSize / 2.0 - kMaxShadowBlur - 10;
  for (const Camera& settings : cameras) {
    const RenderCamera camera =
        CameraAt({50, 20, -300}, {-20, 130, 5}, settings);
    const Mat4 world_from_camera = glm::inverse(camera.view_from_world);
    const Mat4 clip_from_view = camera.ClipFromView(kAspect);
    double farthest = 0;
    for (int i = 0; i < 2'000; ++i) {
      const RenderDirectionalLight light{
          .direction = glm::normalize(
              Vec3(Random(-1, 1), Random(-1, 1), Random(-1, 1)))};
      const auto cascades = FitShadowCascades(camera, kAspect, light);
      ASSERT_TRUE(cascades.has_value());
      EXPECT_NEAR(cascades->back().end, 100, 1e-3f);
      float start = settings.near_plane;
      for (const ShadowCascade& cascade : *cascades) {
        EXPECT_GT(cascade.end, cascade.blend_start);
        // The corners of the part of the view, which are what is farthest out.
        for (int corner = 0; corner < 8; ++corner) {
          const float distance = (corner & 4) != 0 ? start : cascade.end;
          const Vec4 at_1 = clip_from_view * Vec4(1, 1, -distance, 1);
          const Vec4 at_0 = clip_from_view * Vec4(0, 0, -distance, 1);
          const Vec2 size =
              Vec2(at_1.w) / Vec2(at_1.x - at_0.x, at_1.y - at_0.y);
          const Vec3 point =
              world_from_camera * Vec4((corner & 1) != 0 ? size.x : -size.x,
                                       (corner & 2) != 0 ? size.y : -size.y,
                                       -distance, 1);
          const glm::dvec3 place = Project(cascade, point);
          const double out = std::max(std::abs(place.x), std::abs(place.y));
          ASSERT_LT(out, kNeeded);
          farthest = std::max(farthest, out);
          ASSERT_GT(place.z, 0);
          // What is above the point, towards the light, is seen as well.
          const Vec3 above =
              point - light.direction * (kShadowCasterDistance - 1);
          ASSERT_LT(Project(cascade, above).z, 1);
          ASSERT_GT(Project(cascade, above).z, place.z);
        }
        start = cascade.blend_start;
      }
    }
    EXPECT_GT(farthest, kNeeded - 5);  // No texels are wasted.
  }
}

TEST_F(ShadowCascadesTest, AreFinerCloseToTheCamera) {
  const auto cascades = FitShadowCascades(CameraAt({}, {}), 16.0f / 9, light_);
  ASSERT_TRUE(cascades.has_value());
  EXPECT_LT((*cascades)[0].texel_size, 0.012f);
  for (size_t i = 1; i < kShadowCascades; ++i) {
    EXPECT_GT((*cascades)[i].texel_size, (*cascades)[i - 1].texel_size);
  }
}

// Otherwise the edges of shadows would crawl whenever the camera moves.
TEST_F(ShadowCascadesTest, MoveByWholeTexels) {
  const Vec3 origin(120, 30, -250);
  const auto before = FitShadowCascades(CameraAt(origin, {}), 1.5f, light_);
  ASSERT_TRUE(before.has_value());
  const Vec3 point = origin + Vec3(1, -2, -6);
  int moved = 0;
  for (int i = 0; i < 500; ++i) {
    const Vec3 offset(Random(-0.1f, 0.1f), Random(-0.1f, 0.1f),
                      Random(-0.1f, 0.1f));
    const Vec3 euler(Random(-60, 60), Random(-180, 180), Random(-30, 30));
    const auto after =
        FitShadowCascades(CameraAt(origin + offset, euler), 1.5f, light_);
    ASSERT_TRUE(after.has_value());
    for (size_t j = 0; j < kShadowCascades; ++j) {
      EXPECT_EQ((*after)[j].texel_size, (*before)[j].texel_size);
      EXPECT_EQ((*after)[j].end, (*before)[j].end);
      const glm::dvec3 shift =
          Project((*after)[j], point) - Project((*before)[j], point);
      ASSERT_NEAR(shift.x, std::round(shift.x), 0.02);
      ASSERT_NEAR(shift.y, std::round(shift.y), 0.02);
      moved += std::abs(shift.x) > 0.5 ? 1 : 0;
    }
  }
  EXPECT_GT(moved, 100);  // Otherwise the test shows nothing.
}

TEST_F(ShadowCascadesTest, WorkForEveryDirection) {
  for (int i = 0; i < 1'000; ++i) {
    RenderDirectionalLight light;
    light.direction = i == 0   ? Vec3(0, -1, 0)
                      : i == 1 ? Vec3(0, 1, 0)
                               : glm::normalize(Vec3(Random(-0.2f, 0.2f), -1,
                                                     Random(-0.2f, 0.2f)));
    const auto cascades = FitShadowCascades(CameraAt({}, {}), 1, light);
    ASSERT_TRUE(cascades.has_value());
    const Mat3 axes((*cascades)[0].view.view_from_world);
    EXPECT_NEAR(glm::determinant(axes), 1, 1e-4f);
    const Vec3 seen = axes * light.direction;
    EXPECT_NEAR(seen.z, -1, 1e-4f);
  }
}

TEST_F(ShadowCascadesTest, NothingWithoutShadows) {
  const RenderCamera camera = CameraAt({}, {}, {.near_plane = 2});
  RenderDirectionalLight light = light_;
  light.cast_shadows = false;
  EXPECT_FALSE(FitShadowCascades(camera, 1, light).has_value());
  light.cast_shadows = true;
  EXPECT_TRUE(FitShadowCascades(camera, 1, light).has_value());
  for (const float distance :
       {2.0f, 0.0f, -1.0f, std::numeric_limits<float>::infinity(),
        std::numeric_limits<float>::quiet_NaN()}) {
    light.shadow_distance = distance;
    EXPECT_FALSE(FitShadowCascades(camera, 1, light).has_value()) << distance;
  }
}

}  // namespace
}  // namespace moengine
