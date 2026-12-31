#include "helper_lines.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>

#include "moengine/physics/components.h"
#include "moengine/renderer/components.h"

namespace moengine {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;
constexpr Color kColliderColor = {0.1f, 0.9f, 0.2f, 1};
constexpr Color kLightColor = {1, 0.75f, 0.1f, 1};
constexpr Color kCameraColor = {0.5f, 0.7f, 1, 1};

// Draws in the space of something, whose axes may be scaled.
class Pen {
 public:
  Pen(const Mat4& world, const Color& color, std::vector<RenderLine>& lines)
      : world_(world), color_(color), lines_(lines) {}

  void Line(const Vec3& from, const Vec3& to) const {
    lines_.push_back({.from = Vec3(world_ * Vec4(from, 1)),
                      .to = Vec3(world_ * Vec4(to, 1)),
                      .color = color_});
  }

  // Part of a circle, from `x` towards `y`, which are its radii.
  void Arc(const Vec3& center, const Vec3& x, const Vec3& y,
           float angle = 2 * kPi) const {
    const int count = std::max(4, static_cast<int>(angle / kPi * 24));
    Vec3 last = center + x;
    for (int i = 1; i <= count; ++i) {
      const float a = angle * static_cast<float>(i) / static_cast<float>(count);
      const Vec3 next = center + x * std::cos(a) + y * std::sin(a);
      Line(last, next);
      last = next;
    }
  }

  void Sphere(const Vec3& center, float radius) const {
    const Vec3 x(radius, 0, 0);
    const Vec3 y(0, radius, 0);
    const Vec3 z(0, 0, radius);
    Arc(center, x, y);
    Arc(center, y, z);
    Arc(center, z, x);
  }

  void Box(const Vec3& center, const Vec3& half) const {
    for (int axis = 0; axis < 3; ++axis) {
      for (const float u : {-1.0f, 1.0f}) {
        for (const float v : {-1.0f, 1.0f}) {
          Vec3 corner;
          corner[axis] = -1;
          corner[(axis + 1) % 3] = u;
          corner[(axis + 2) % 3] = v;
          Vec3 other = corner;
          other[axis] = 1;
          Line(center + corner * half, center + other * half);
        }
      }
    }
  }

  // `height` includes both round ends.
  void Capsule(const Vec3& center, float radius, float height) const {
    const Vec3 up(0, std::max(height / 2 - radius, 0.0f), 0);
    const Vec3 y(0, radius, 0);
    const std::array<Vec3, 2> sides = {Vec3(radius, 0, 0), Vec3(0, 0, radius)};
    Arc(center + up, sides[0], sides[1]);
    Arc(center - up, sides[0], sides[1]);
    for (const Vec3& side : sides) {
      Arc(center + up, side, y, kPi);
      Arc(center - up, side, -y, kPi);
      Line(center + up + side, center - up + side);
      Line(center + up - side, center - up - side);
    }
  }

 private:
  const Mat4 world_;
  const Color color_;
  std::vector<RenderLine>& lines_;
};

// As the shapes in body_shapes.cc of the physics module.
void AddColliders(const Scene& scene, Entity entity, const Trs& place,
                  std::vector<RenderLine>& lines) {
  const Pen pen(
      ComposeTrs({.position = place.position, .rotation = place.rotation}),
      kColliderColor, lines);
  const Vec3 scale = glm::abs(place.scale);
  if (const auto* const box = scene.TryGet<BoxCollider>(entity)) {
    pen.Box(place.scale * box->offset, box->size * scale / 2.0f);
  }
  if (const auto* const sphere = scene.TryGet<SphereCollider>(entity)) {
    pen.Sphere(place.scale * sphere->offset,
               sphere->radius * std::max({scale.x, scale.y, scale.z}));
  }
  if (const auto* const capsule = scene.TryGet<CapsuleCollider>(entity)) {
    pen.Capsule(place.scale * capsule->offset,
                capsule->radius * std::max(scale.x, scale.z),
                capsule->height * scale.y);
  }
  if (const auto* const body = scene.TryGet<CharacterController>(entity)) {
    pen.Capsule(place.scale * body->offset,
                body->radius * std::max(scale.x, scale.z),
                body->height * scale.y);
  }
}

// `place` has no scale, since lights ignore it.
void AddLights(const Scene& scene, Entity entity, const Mat4& place,
               std::vector<RenderLine>& lines) {
  const Pen pen(place, kLightColor, lines);
  if (const auto* const point = scene.TryGet<PointLight>(entity)) {
    pen.Sphere(Vec3(0), point->range);
  }
  if (const auto* const spot = scene.TryGet<SpotLight>(entity)) {
    // The edge of the light on a sphere, and lines to it.
    const float radius = spot->range * std::sin(spot->outer_angle);
    const Vec3 end(0, 0, -spot->range * std::cos(spot->outer_angle));
    const Vec3 x(radius, 0, 0);
    const Vec3 y(0, radius, 0);
    pen.Arc(end, x, y);
    for (const Vec3& side : {x, -x, y, -y}) pen.Line(Vec3(0), end + side);
  }
  if (scene.TryGet<DirectionalLight>(entity)) {
    constexpr float kRadius = 0.4f;
    pen.Arc(Vec3(0), Vec3(kRadius, 0, 0), Vec3(0, kRadius, 0));
    for (int i = 0; i < 8; ++i) {
      const float angle = static_cast<float>(i) * kPi / 4;
      const Vec3 from(kRadius * std::cos(angle), kRadius * std::sin(angle), 0);
      pen.Line(from, from + Vec3(0, 0, -1.5f));
    }
  }
}

void AddCamera(const Camera& camera, const Mat4& place, float aspect,
               std::vector<RenderLine>& lines) {
  const Pen pen(place, kCameraColor, lines);
  const bool is_flat = camera.projection == Projection::kOrthographic;
  // It sees without an end, but a few meters show the direction.
  constexpr float kLength = 5;
  const auto corner = [&](float distance, float x, float y) {
    const float half =
        is_flat ? camera.ortho_size : distance * std::tan(camera.fov / 2);
    return Vec3(x * half * aspect, y * half, -distance);
  };
  constexpr std::array<Vec2, 4> kCorners = {Vec2(-1, -1), Vec2(1, -1),
                                            Vec2(1, 1), Vec2(-1, 1)};
  for (size_t i = 0; i < 4; ++i) {
    const Vec2 a = kCorners.at(i);
    const Vec2 b = kCorners.at((i + 1) % 4);
    for (const float distance : {camera.near_plane, kLength}) {
      pen.Line(corner(distance, a.x, a.y), corner(distance, b.x, b.y));
    }
    pen.Line(corner(camera.near_plane, a.x, a.y), corner(kLength, a.x, a.y));
  }
}

}  // namespace

void AddGrid(const Vec3& center, float distance,
             std::vector<RenderLine>& lines) {
  constexpr int kHalfCount = 30;
  // 1, 10, 100 and so on.
  const float step =
      std::pow(10.0f, std::max(0.0f, std::floor(std::log10(distance / 8))));
  const Vec2 middle =
      glm::round(Vec2(center.x, center.z) / step / 10.0f) * 10.0f;
  const float reach = kHalfCount * step;
  for (int i = -kHalfCount; i <= kHalfCount; ++i) {
    for (const bool along_x : {true, false}) {
      const float number =
          static_cast<float>(i) + (along_x ? middle.y : middle.x);
      const float place = number * step;
      const Vec2 origin = middle * step;
      Color color = {0.35f, 0.35f, 0.35f, 0.25f};
      if (std::fmod(number, 10.0f) == 0) color.a = 0.6f;
      // The axes.
      if (number == 0) {
        color = along_x ? Color{0.8f, 0.1f, 0.1f, 0.9f}
                        : Color{0.1f, 0.2f, 0.9f, 0.9f};
      }
      lines.push_back(along_x ? RenderLine{.from = {origin.x - reach, 0, place},
                                           .to = {origin.x + reach, 0, place},
                                           .color = color}
                              : RenderLine{.from = {place, 0, origin.y - reach},
                                           .to = {place, 0, origin.y + reach},
                                           .color = color});
    }
  }
}

void AddHelpers(const Scene& scene, Entity entity, float aspect,
                std::vector<RenderLine>& lines) {
  // Such as something with a scale of zero, which has no direction.
  const std::optional<Trs> place = DecomposeTrs(scene.WorldMatrix(entity));
  if (!place) return;
  const Mat4 unscaled =
      ComposeTrs({.position = place->position, .rotation = place->rotation});
  AddColliders(scene, entity, *place, lines);
  AddLights(scene, entity, unscaled, lines);
  if (const auto* const camera = scene.TryGet<Camera>(entity)) {
    AddCamera(*camera, unscaled, aspect, lines);
  }
}

}  // namespace moengine
