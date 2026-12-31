// The camera of the 3D view. It is not part of the scene.

#ifndef MOENGINE_EDITOR_UI_SRC_VIEWPORT_CAMERA_H_
#define MOENGINE_EDITOR_UI_SRC_VIEWPORT_CAMERA_H_

#include "moengine/core/math.h"

namespace moengine {

// Looks at a point from some distance, with its top always up. All movements
// are in pixels of the view, whose height is `height`.
class ViewportCamera {
 public:
  static constexpr float kFov = 1.0472f;  // Vertical, in radians.
  static constexpr float kNearPlane = 0.05f;

  Vec3 position() const { return target_ - Forward() * distance_; }
  Quat rotation() const;
  Mat4 ViewFromWorld() const;
  const Vec3& target() const { return target_; }
  float distance() const { return distance_; }

  // Around the target.
  void Orbit(const Vec2& pixels, float height);
  // Turns the head, so the target moves.
  void Look(const Vec2& pixels, float height);
  // What is at the distance of the target stays under the pointer.
  void Pan(const Vec2& pixels, float height);
  // Steps of the wheel, positive to come closer.
  void Zoom(float steps);
  // `direction` is right, up and back, from the camera's view.
  void Fly(const Vec3& direction, float seconds);
  // Looks at a point from the same side.
  void Focus(const Vec3& point, float distance);

 private:
  Vec3 Forward() const { return rotation() * kWorldForward; }
  void Turn(const Vec2& pixels, float height);

  Vec3 target_ = Vec3(0);
  float distance_ = 10;
  float yaw_ = 0.6f;  // In radians.
  float pitch_ = -0.45f;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_VIEWPORT_CAMERA_H_
