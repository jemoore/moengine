// Math types and helpers. Conventions (docs/design/01-architecture.md):
// right-handed, +Y up, -Z forward, meters, radians, column-major matrices,
// reversed depth (near = 1, far = 0).

#ifndef MOENGINE_CORE_MATH_H_
#define MOENGINE_CORE_MATH_H_

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <limits>
#include <optional>

namespace moengine {

using Vec2 = glm::vec2;
using Vec3 = glm::vec3;
using Vec4 = glm::vec4;
using Mat3 = glm::mat3;
using Mat4 = glm::mat4;
using Quat = glm::quat;

inline constexpr Vec3 kWorldUp = {0.0f, 1.0f, 0.0f};
inline constexpr Vec3 kWorldForward = {0.0f, 0.0f, -1.0f};

// Perspective projection with an infinite far plane.
Mat4 PerspectiveReversedZ(float vertical_fov, float aspect, float near_plane);

// Orthographic projection. `half_height` is half the visible height.
Mat4 OrthographicReversedZ(float half_height, float aspect, float near_plane,
                           float far_plane);

struct Trs {
  Vec3 position = Vec3(0.0f);
  Quat rotation = glm::identity<Quat>();
  Vec3 scale = Vec3(1.0f);
};

// Applies scale, then rotation, then translation.
Mat4 ComposeTrs(const Trs& trs);

// The inverse of ComposeTrs. A mirrored matrix yields a negative X scale.
// Returns nothing if the matrix has zero scale or shear, which a Trs cannot
// represent.
std::optional<Trs> DecomposeTrs(const Mat4& matrix);

// Euler angles in degrees: x is pitch, y is yaw, z is roll. Applied as roll,
// then pitch, then yaw.
Quat QuatFromEulerDegrees(const Vec3& degrees);
Vec3 EulerDegreesFromQuat(const Quat& rotation);

// The rotation of something that looks along `forward`, whose top points to
// `up` as far as possible. Nothing if they are zero or on one line.
std::optional<Quat> LookRotation(const Vec3& forward, const Vec3& up);

// Linear RGB, not sRGB. Channels may exceed 1 for light; alpha may not.
struct Color {
  float r = 1.0f;
  float g = 1.0f;
  float b = 1.0f;
  float a = 1.0f;

  friend bool operator==(const Color&, const Color&) = default;
};

// Converts color channels. Alpha must not be converted.
float LinearFromSrgb(float value);
float SrgbFromLinear(float value);
Vec3 LinearFromSrgb(const Vec3& color);
Vec3 SrgbFromLinear(const Vec3& color);

// Axis-aligned bounding box. Empty by default.
struct Aabb {
  Vec3 min = Vec3(std::numeric_limits<float>::infinity());
  Vec3 max = Vec3(-std::numeric_limits<float>::infinity());

  bool IsEmpty() const;
  // Undefined for an empty box.
  Vec3 Center() const { return (min + max) * 0.5f; }
  Vec3 Extents() const { return (max - min) * 0.5f; }

  void Include(const Vec3& point);
  void Include(const Aabb& other);
};

// The smallest box around `box` after an affine transform.
Aabb TransformAabb(const Aabb& box, const Mat4& matrix);

}  // namespace moengine

#endif  // MOENGINE_CORE_MATH_H_
