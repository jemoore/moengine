#include "viewport_camera.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace moengine {
namespace {

constexpr float kMinDistance = 0.05f;
constexpr float kMaxDistance = 10'000;
constexpr float kMaxCoordinate = 100'000;

Vec3 Limited(const Vec3& point) {
  return glm::clamp(point, Vec3(-kMaxCoordinate), Vec3(kMaxCoordinate));
}

}  // namespace

Quat ViewportCamera::rotation() const {
  return glm::angleAxis(yaw_, kWorldUp) * glm::angleAxis(pitch_, Vec3(1, 0, 0));
}

Mat4 ViewportCamera::ViewFromWorld() const {
  return glm::inverse(
      ComposeTrs({.position = position(), .rotation = rotation()}));
}

void ViewportCamera::Turn(const Vec2& pixels, float height) {
  // Half a turn for the whole height.
  const float speed = std::numbers::pi_v<float> / std::max(height, 1.0f);
  yaw_ = std::remainder(yaw_ - pixels.x * speed, 2 * std::numbers::pi_v<float>);
  // Not quite straight up or down, where the top has no direction.
  constexpr float kMaxPitch = 1.55f;
  pitch_ = std::clamp(pitch_ - pixels.y * speed, -kMaxPitch, kMaxPitch);
}

void ViewportCamera::Orbit(const Vec2& pixels, float height) {
  Turn(pixels, height);
}

void ViewportCamera::Look(const Vec2& pixels, float height) {
  const Vec3 eye = position();
  Turn(pixels, height);
  target_ = eye + Forward() * distance_;
}

void ViewportCamera::Pan(const Vec2& pixels, float height) {
  const float size =
      2 * distance_ * std::tan(kFov / 2) / std::max(height, 1.0f);
  target_ = Limited(target_ +
                    rotation() * Vec3(-pixels.x * size, pixels.y * size, 0));
}

void ViewportCamera::Zoom(float steps) {
  distance_ = std::clamp(distance_ * std::pow(0.85f, steps), kMinDistance,
                         kMaxDistance);
}

void ViewportCamera::Fly(const Vec3& direction, float seconds) {
  // Faster where everything is larger.
  const float speed = std::clamp(distance_, 2.0f, 200.0f);
  target_ = Limited(target_ + rotation() * direction * speed * seconds);
}

void ViewportCamera::Focus(const Vec3& point, float distance) {
  target_ = Limited(point);
  distance_ = std::clamp(distance, kMinDistance, kMaxDistance);
}

}  // namespace moengine
