#include "moengine/core/math.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/constants.hpp>
#include <limits>

#include "moengine/core/check.h"

namespace moengine {

Mat4 PerspectiveReversedZ(float vertical_fov, float aspect, float near_plane) {
  MO_CHECK(vertical_fov > 0.0f && vertical_fov < glm::pi<float>(),
           "field of view must be between 0 and pi");
  MO_CHECK(aspect > 0.0f && near_plane > 0.0f,
           "aspect and near plane must be positive");
  const float focal = 1.0f / std::tan(vertical_fov * 0.5f);
  Mat4 result(0.0f);
  result[0][0] = focal / aspect;
  result[1][1] = focal;
  result[2][3] = -1.0f;       // w = -z
  result[3][2] = near_plane;  // depth = near / -z
  return result;
}

Mat4 OrthographicReversedZ(float half_height, float aspect, float near_plane,
                           float far_plane) {
  MO_CHECK(half_height > 0.0f && aspect > 0.0f && far_plane > near_plane,
           "orthographic volume must not be empty");
  Mat4 result(1.0f);
  result[0][0] = 1.0f / (half_height * aspect);
  result[1][1] = 1.0f / half_height;
  result[2][2] = 1.0f / (far_plane - near_plane);
  result[3][2] = far_plane / (far_plane - near_plane);
  return result;
}

Mat4 ComposeTrs(const Trs& trs) {
  const Mat3 rotation = glm::mat3_cast(trs.rotation);
  return Mat4(Vec4(rotation[0] * trs.scale.x, 0.0f),
              Vec4(rotation[1] * trs.scale.y, 0.0f),
              Vec4(rotation[2] * trs.scale.z, 0.0f), Vec4(trs.position, 1.0f));
}

std::optional<Trs> DecomposeTrs(const Mat4& matrix) {
  constexpr float kMinScale = 1e-8f;
  constexpr float kMaxShear = 1e-3f;  // Cosine between axes; 0 is square.

  Mat3 axes(matrix);
  Vec3 scale(glm::length(axes[0]), glm::length(axes[1]), glm::length(axes[2]));
  // All conditions are written so that NaN is rejected as well.
  const auto is_scale = [](float s) {
    return s > kMinScale && s <= std::numeric_limits<float>::max();
  };
  if (!is_scale(scale.x) || !is_scale(scale.y) || !is_scale(scale.z)) {
    return std::nullopt;
  }
  for (int i = 0; i < 3; ++i) {
    axes[i] /= scale[i];
    if (!std::isfinite(matrix[3][i])) return std::nullopt;
  }
  const auto is_square = [](const Vec3& a, const Vec3& b) {
    return std::abs(glm::dot(a, b)) <= kMaxShear;
  };
  if (!is_square(axes[0], axes[1]) || !is_square(axes[0], axes[2]) ||
      !is_square(axes[1], axes[2])) {
    return std::nullopt;
  }
  if (glm::determinant(axes) < 0.0f) {
    scale.x = -scale.x;
    axes[0] = -axes[0];
  }
  return Trs{.position = Vec3(matrix[3]),
             .rotation = glm::normalize(glm::quat_cast(axes)),
             .scale = scale};
}

Quat QuatFromEulerDegrees(const Vec3& degrees) {
  const Vec3 radians = glm::radians(degrees);
  return glm::angleAxis(radians.y, Vec3(0.0f, 1.0f, 0.0f)) *
         glm::angleAxis(radians.x, Vec3(1.0f, 0.0f, 0.0f)) *
         glm::angleAxis(radians.z, Vec3(0.0f, 0.0f, 1.0f));
}

Vec3 EulerDegreesFromQuat(const Quat& rotation) {
  // Element names are m[column][row].
  const Mat3 m = glm::mat3_cast(glm::normalize(rotation));
  const float sin_pitch = std::clamp(-m[2][1], -1.0f, 1.0f);
  Vec3 radians;
  radians.x = std::asin(sin_pitch);
  if (std::abs(sin_pitch) < 0.99999f) {
    radians.y = std::atan2(m[2][0], m[2][2]);
    radians.z = std::atan2(m[0][1], m[1][1]);
  } else {
    // Looking straight up or down, yaw and roll turn about the same axis.
    // Express all of it as yaw.
    radians.y = std::atan2(-m[0][2], m[0][0]);
    radians.z = 0.0f;
  }
  return glm::degrees(radians);
}

std::optional<Quat> LookRotation(const Vec3& forward, const Vec3& up) {
  if (!(glm::length(forward) > 0) || !(glm::length(up) > 0)) {
    return std::nullopt;
  }
  const Vec3 back = -glm::normalize(forward);
  const Vec3 right = glm::cross(glm::normalize(up), back);
  if (!(glm::length(right) > 1e-6f)) return std::nullopt;
  const Vec3 x = glm::normalize(right);
  return glm::normalize(glm::quat_cast(Mat3(x, glm::cross(back, x), back)));
}

float LinearFromSrgb(float value) {
  return value <= 0.04045f ? value / 12.92f
                           : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

float SrgbFromLinear(float value) {
  return value <= 0.0031308f ? value * 12.92f
                             : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
}

Vec3 LinearFromSrgb(const Vec3& color) {
  return {LinearFromSrgb(color.x), LinearFromSrgb(color.y),
          LinearFromSrgb(color.z)};
}

Vec3 SrgbFromLinear(const Vec3& color) {
  return {SrgbFromLinear(color.x), SrgbFromLinear(color.y),
          SrgbFromLinear(color.z)};
}

bool Aabb::IsEmpty() const {
  return min.x > max.x || min.y > max.y || min.z > max.z;
}

void Aabb::Include(const Vec3& point) {
  min = glm::min(min, point);
  max = glm::max(max, point);
}

void Aabb::Include(const Aabb& other) {
  min = glm::min(min, other.min);
  max = glm::max(max, other.max);
}

Aabb TransformAabb(const Aabb& box, const Mat4& matrix) {
  if (box.IsEmpty()) return box;
  const Vec3 center = Vec3(matrix * Vec4(box.Center(), 1.0f));
  const Vec3 half = box.Extents();
  const Mat3 axes(matrix);
  const Vec3 extents = glm::abs(axes[0]) * half.x + glm::abs(axes[1]) * half.y +
                       glm::abs(axes[2]) * half.z;
  return Aabb{.min = center - extents, .max = center + extents};
}

}  // namespace moengine
