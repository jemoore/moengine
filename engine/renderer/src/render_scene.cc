#include "moengine/renderer/render_scene.h"

#include <algorithm>
#include <cmath>

namespace moengine {
namespace {

bool IsFinite(const Mat4& matrix) {
  for (int column = 0; column < 4; ++column) {
    for (int row = 0; row < 4; ++row) {
      if (!std::isfinite(matrix[column][row])) return false;
    }
  }
  return true;
}

// Nothing for vectors that are too short, or not finite.
std::optional<Vec3> Direction(const Vec3& vector) {
  const float length = glm::length(vector);
  if (!(length > 1e-12f) || !std::isfinite(length)) return std::nullopt;
  return vector / length;
}

// The inverse of `world` without its scale and shear. Keeps the direction of
// view. Nothing if the matrix is flat.
std::optional<Mat4> ViewFromWorld(const Mat4& world) {
  const std::optional<Vec3> back = Direction(Vec3(world[2]));
  const std::optional<Vec3> up = Direction(Vec3(world[1]));
  if (!back || !up) return std::nullopt;
  const std::optional<Vec3> right = Direction(glm::cross(*up, *back));
  if (!right) return std::nullopt;
  const Mat3 rotation(*right, glm::cross(*back, *right), *back);
  const Mat3 inverse = glm::transpose(rotation);
  Mat4 result(inverse);
  result[3] = Vec4(-(inverse * Vec3(world[3])), 1);
  return result;
}

bool IsBright(const Vec3& light) {
  return light.x > 0 || light.y > 0 || light.z > 0;
}

}  // namespace

Mat4 RenderCamera::ClipFromView(float aspect) const {
  if (settings.projection == Projection::kOrthographic) {
    return OrthographicReversedZ(settings.ortho_size, aspect,
                                 settings.near_plane,
                                 settings.near_plane + kOrthographicDepth);
  }
  return PerspectiveReversedZ(settings.fov, aspect, settings.near_plane);
}

std::optional<RenderCamera> CameraOf(const Scene& scene, Entity entity) {
  if (!scene.IsAlive(entity)) return std::nullopt;
  const auto* const camera = scene.TryGet<Camera>(entity);
  if (!camera) return std::nullopt;
  const Mat4& world = scene.WorldMatrix(entity);
  if (!IsFinite(world)) return std::nullopt;
  const std::optional<Mat4> view = ViewFromWorld(world);
  if (!view) return std::nullopt;
  return RenderCamera{.view_from_world = *view, .settings = *camera};
}

RenderScene ExtractRenderScene(const Scene& scene, const DrawOffsets& offsets) {
  RenderScene result;
  bool has_environment = false;
  std::unordered_map<Entity, const Mat4*> inherited;
  for (const Entity entity : scene.InOrder()) {
    const Mat4* offset = nullptr;
    if (!offsets.empty()) {
      if (const auto own = offsets.find(entity); own != offsets.end()) {
        offset = &own->second;
      } else if (const auto above = inherited.find(scene.Parent(entity));
                 above != inherited.end()) {
        offset = above->second;
      }
      if (offset) inherited.emplace(entity, offset);
    }
    const auto* const environment = scene.TryGet<Environment>(entity);
    if (environment && !has_environment) {
      result.environment = *environment;
      has_environment = true;
    }

    const auto* const camera = scene.TryGet<Camera>(entity);
    const auto* const renderer = scene.TryGet<MeshRenderer>(entity);
    const auto* const sun = scene.TryGet<DirectionalLight>(entity);
    const auto* const point = scene.TryGet<PointLight>(entity);
    const auto* const spot = scene.TryGet<SpotLight>(entity);
    if (!camera && !renderer && !sun && !point && !spot) continue;
    const Mat4 world = offset ? *offset * scene.WorldMatrix(entity)
                              : scene.WorldMatrix(entity);
    if (!IsFinite(world)) continue;

    if (camera && (!result.camera ||
                   camera->priority > result.camera->settings.priority)) {
      if (const std::optional<Mat4> view = ViewFromWorld(world)) {
        result.camera = {.view_from_world = *view, .settings = *camera};
      }
    }
    if (renderer && renderer->visible && !renderer->mesh.id.is_nil()) {
      RenderObject& object = result.objects.emplace_back();
      object.entity = entity;
      object.mesh = renderer->mesh.id;
      for (const AssetRef& material : renderer->materials) {
        object.materials.push_back(material.id);
      }
      object.overrides = renderer->overrides;
      object.world_from_object = world;
      object.cast_shadows = renderer->cast_shadows;
      object.receive_shadows = renderer->receive_shadows;
    }

    const std::optional<Vec3> forward = Direction(-Vec3(world[2]));
    if (sun && forward) {
      const Vec3 illuminance = sun->color * sun->intensity;
      if (IsBright(illuminance)) {
        result.directional_lights.push_back(
            {.direction = *forward,
             .illuminance = illuminance,
             .angular_size = sun->angular_size,
             .cast_shadows = sun->cast_shadows,
             .shadow_distance = sun->shadow_distance,
             .shadow_bias = sun->shadow_bias});
      }
    }
    if (point) {
      const Vec3 intensity = point->color * point->intensity;
      if (IsBright(intensity)) {
        result.local_lights.push_back({.position = Vec3(world[3]),
                                       .intensity = intensity,
                                       .range = point->range,
                                       .cast_shadows = point->cast_shadows,
                                       .shadow_bias = point->shadow_bias});
      }
    }
    if (spot && forward) {
      const Vec3 intensity = spot->color * spot->intensity;
      if (IsBright(intensity) && spot->outer_angle > 0) {
        result.local_lights.push_back(
            {.position = Vec3(world[3]),
             .intensity = intensity,
             .range = spot->range,
             .cast_shadows = spot->cast_shadows,
             .shadow_bias = spot->shadow_bias,
             .is_spot = true,
             .direction = *forward,
             .inner_angle = std::min(spot->inner_angle, spot->outer_angle),
             .outer_angle = spot->outer_angle});
      }
    }
  }
  return result;
}

}  // namespace moengine
