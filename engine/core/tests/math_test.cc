#include "moengine/core/math.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <optional>

namespace moengine {
namespace {

void ExpectNear(const Vec3& actual, const Vec3& expected,
                float tolerance = 1e-4f) {
  for (int i = 0; i < 3; ++i) {
    EXPECT_NEAR(actual[i], expected[i], tolerance) << "component " << i;
  }
}

// Rotations q and -q are the same.
void ExpectSameRotation(const Quat& a, const Quat& b) {
  EXPECT_NEAR(std::abs(glm::dot(a, b)), 1.0f, 1e-5f);
}

Vec3 Project(const Mat4& projection, const Vec3& point) {
  const Vec4 clip = projection * Vec4(point, 1.0f);
  return Vec3(clip) / clip.w;
}

TEST(ProjectionTest, PerspectiveReversesDepth) {
  const Mat4 projection = PerspectiveReversedZ(glm::radians(90.0f), 2.0f, 0.1f);
  EXPECT_NEAR(Project(projection, {0, 0, -0.1f}).z, 1.0f, 1e-6f);
  EXPECT_NEAR(Project(projection, {0, 0, -0.2f}).z, 0.5f, 1e-6f);
  EXPECT_NEAR(Project(projection, {0, 0, -1e6f}).z, 0.0f, 1e-6f);
  // At 90 degrees, the top edge is as high as it is far away.
  ExpectNear(Project(projection, {20, 10, -10}), {1, 1, 0.01f});
}

TEST(ProjectionTest, OrthographicReversesDepth) {
  const Mat4 projection = OrthographicReversedZ(5.0f, 2.0f, 1.0f, 11.0f);
  ExpectNear(Project(projection, {10, 5, -1}), {1, 1, 1});
  ExpectNear(Project(projection, {-10, -5, -11}), {-1, -1, 0});
  ExpectNear(Project(projection, {0, 0, -6}), {0, 0, 0.5f});
}

TEST(ProjectionDeathTest, RejectsImpossibleVolumes) {
  EXPECT_DEATH(PerspectiveReversedZ(0.0f, 1.0f, 0.1f), "field of view");
  EXPECT_DEATH(PerspectiveReversedZ(1.0f, 1.0f, 0.0f), "near plane");
  EXPECT_DEATH(OrthographicReversedZ(1.0f, 1.0f, 2.0f, 2.0f), "empty");
}

TEST(TrsTest, AppliesScaleThenRotationThenTranslation) {
  const Mat4 matrix = ComposeTrs({.position = {10, 0, 0},
                                  .rotation = QuatFromEulerDegrees({0, 90, 0}),
                                  .scale = {2, 1, 1}});
  // +X is scaled to 2 and turned by the yaw onto -Z.
  ExpectNear(Vec3(matrix * Vec4(1, 0, 0, 1)), {10, 0, -2});
}

TEST(TrsTest, DecomposeInvertsCompose) {
  const Trs trs{.position = {1, -2, 3},
                .rotation = QuatFromEulerDegrees({20, -130, 45}),
                .scale = {0.5f, 2, 3}};
  const std::optional<Trs> result = DecomposeTrs(ComposeTrs(trs));
  ASSERT_TRUE(result.has_value());
  ExpectNear(result->position, trs.position);
  ExpectNear(result->scale, trs.scale);
  ExpectSameRotation(result->rotation, trs.rotation);
}

TEST(TrsTest, DecomposeKeepsMirroring) {
  const Mat4 mirrored = ComposeTrs({.scale = {1, -2, 1}});
  const std::optional<Trs> result = DecomposeTrs(mirrored);
  ASSERT_TRUE(result.has_value());
  EXPECT_LT(result->scale.x, 0.0f);
  const Mat4 rebuilt = ComposeTrs(*result);
  for (int column = 0; column < 4; ++column) {
    ExpectNear(Vec3(rebuilt[column]), Vec3(mirrored[column]));
  }
}

TEST(TrsTest, DecomposeRejectsWhatTrsCannotExpress) {
  EXPECT_FALSE(DecomposeTrs(ComposeTrs({.scale = {1, 0, 1}})).has_value());
  Mat4 sheared(1.0f);
  sheared[1][0] = 0.5f;
  EXPECT_FALSE(DecomposeTrs(sheared).has_value());
  EXPECT_FALSE(DecomposeTrs(Mat4(std::nanf(""))).has_value());
  // The inverse of a matrix with zero scale.
  constexpr float kInfinity = std::numeric_limits<float>::infinity();
  EXPECT_FALSE(DecomposeTrs(Mat4(kInfinity)).has_value());
  Mat4 far_away(1.0f);
  far_away[3][1] = kInfinity;
  EXPECT_FALSE(DecomposeTrs(far_away).has_value());
}

TEST(EulerTest, AnglesTurnTheExpectedWay) {
  ExpectNear(QuatFromEulerDegrees({90, 0, 0}) * kWorldForward, {0, 1, 0});
  ExpectNear(QuatFromEulerDegrees({0, 90, 0}) * kWorldForward, {-1, 0, 0});
  ExpectNear(QuatFromEulerDegrees({0, 0, 90}) * Vec3(1, 0, 0), {0, 1, 0});
}

TEST(EulerTest, RoundTripsAngles) {
  for (const float pitch : {-80.0f, -40.0f, 0.0f, 40.0f, 80.0f}) {
    for (const float yaw : {-170.0f, -85.0f, 0.0f, 85.0f, 170.0f}) {
      for (const float roll : {-170.0f, -85.0f, 0.0f, 85.0f, 170.0f}) {
        const Vec3 angles(pitch, yaw, roll);
        ExpectNear(EulerDegreesFromQuat(QuatFromEulerDegrees(angles)), angles,
                   1e-2f);
      }
    }
  }
}

TEST(EulerTest, RoundTripsRotationWhenLookingStraightUpOrDown) {
  for (const float pitch : {-90.0f, 90.0f}) {
    const Quat rotation = QuatFromEulerDegrees({pitch, 30, 50});
    const Vec3 angles = EulerDegreesFromQuat(rotation);
    EXPECT_EQ(angles.z, 0.0f);
    const Quat rebuilt = QuatFromEulerDegrees(angles);
    EXPECT_NEAR(std::abs(glm::dot(rebuilt, rotation)), 1.0f, 1e-4f);
  }
}

TEST(ColorTest, ConvertsKnownValues) {
  EXPECT_FLOAT_EQ(LinearFromSrgb(0.0f), 0.0f);
  EXPECT_FLOAT_EQ(LinearFromSrgb(1.0f), 1.0f);
  EXPECT_NEAR(LinearFromSrgb(0.5f), 0.214041f, 1e-5f);
  EXPECT_NEAR(SrgbFromLinear(0.214041f), 0.5f, 1e-5f);
  EXPECT_NEAR(LinearFromSrgb(0.02f), 0.02f / 12.92f, 1e-7f);
}

TEST(ColorTest, RoundTripsEvery8BitValue) {
  for (int i = 0; i < 256; ++i) {
    const float value = static_cast<float>(i) / 255.0f;
    ExpectNear(SrgbFromLinear(LinearFromSrgb(Vec3(value))), Vec3(value), 1e-5f);
  }
}

TEST(AabbTest, GrowsToIncludePointsAndBoxes) {
  Aabb box;
  EXPECT_TRUE(box.IsEmpty());
  box.Include(Vec3(1, 2, 3));
  EXPECT_FALSE(box.IsEmpty());
  box.Include(Aabb{.min = {-1, 0, 0}, .max = {0, 0, 0}});
  box.Include(Aabb());
  ExpectNear(box.min, {-1, 0, 0});
  ExpectNear(box.max, {1, 2, 3});
  ExpectNear(box.Center(), {0, 1, 1.5f});
  ExpectNear(box.Extents(), {1, 1, 1.5f});
}

TEST(AabbTest, TransformCoversRotatedBox) {
  const Aabb box{.min = Vec3(-1), .max = Vec3(1)};
  const Aabb result = TransformAabb(
      box, ComposeTrs({.position = {5, 0, 0},
                       .rotation = QuatFromEulerDegrees({0, 45, 0})}));
  const float diagonal = std::sqrt(2.0f);
  ExpectNear(result.min, {5 - diagonal, -1, -diagonal});
  ExpectNear(result.max, {5 + diagonal, 1, diagonal});
  EXPECT_TRUE(TransformAabb(Aabb(), Mat4(1.0f)).IsEmpty());
}

TEST(MathTest, LookRotation) {
  const std::optional<Quat> right = LookRotation(Vec3(5, 0, 0), kWorldUp);
  ASSERT_TRUE(right.has_value());
  EXPECT_LT(glm::distance(*right * kWorldForward, Vec3(1, 0, 0)), 1e-5f);
  EXPECT_LT(glm::distance(*right * kWorldUp, kWorldUp), 1e-5f);
  // `up` need not be at a right angle.
  const std::optional<Quat> down = LookRotation(Vec3(1, -1, 0), kWorldUp);
  ASSERT_TRUE(down.has_value());
  EXPECT_LT(glm::distance(*down * kWorldUp, glm::normalize(Vec3(1, 1, 0))),
            1e-5f);
  EXPECT_FALSE(LookRotation(Vec3(0), kWorldUp));
  EXPECT_FALSE(LookRotation(kWorldForward, Vec3(0)));
  EXPECT_FALSE(LookRotation(-kWorldUp, kWorldUp));
}

}  // namespace
}  // namespace moengine
