#include "draw_list.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>

namespace moengine {
namespace {

struct Item {
  DrawBatch batch;  // Without instances.
  float depth = 0;  // Along the direction of view.
  uint32_t object = 0;
  uint32_t material_slot = 0;

  auto StateKey() const {
    return std::tuple(batch.alpha_mode, batch.double_sided, batch.mirrored,
                      batch.material, batch.mesh, batch.first_index);
  }
};

void AddBatches(std::span<const Item> items, std::vector<DrawBatch>& batches,
                DrawList& list) {
  const Item* previous = nullptr;
  for (const Item& item : items) {
    if (!previous || previous->batch != item.batch) {
      batches.push_back(item.batch);
      batches.back().first_instance =
          static_cast<uint32_t>(list.instances.size());
    }
    ++batches.back().instance_count;
    list.instances.push_back(item.object);
    list.material_slots.push_back(item.material_slot);
    previous = &item;
  }
}

DrawList BuildList(std::span<const RenderObject> objects, const DrawView& view,
                   DrawSource& source, bool only_shadows) {
  const Mat4 clip_from_world = view.clip_from_view * view.view_from_world;
  std::vector<Item> opaque;
  std::vector<Item> blended;
  for (uint32_t i = 0; i < objects.size(); ++i) {
    const RenderObject& object = objects[i];
    if (only_shadows && !object.cast_shadows) continue;
    const DrawMesh mesh = source.FindMesh(object.mesh);
    const Mat4 clip_from_object = clip_from_world * object.world_from_object;
    const bool mirrored = glm::determinant(Mat3(object.world_from_object)) < 0;
    for (const Submesh& submesh : mesh.submeshes) {
      if (!MayBeVisible(submesh.bounds, clip_from_object)) continue;
      const Vec4 center = view.view_from_world * object.world_from_object *
                          Vec4(submesh.bounds.Center(), 1);
      // Too far away or too large for the numbers used here.
      if (!std::isfinite(center.z)) continue;
      DrawMaterial material =
          source.FindMaterial(submesh.material_slot < object.materials.size()
                                  ? object.materials[submesh.material_slot]
                                  : AssetId());
      if (only_shadows) {
        if (material.alpha_mode == AlphaMode::kBlend) continue;
        if (material.alpha_mode == AlphaMode::kOpaque) material.index = 0;
        material.double_sided = false;
      }
      (material.alpha_mode == AlphaMode::kBlend ? blended : opaque)
          .push_back({.batch = {.mesh = mesh.index,
                                .vertices = mesh.vertices,
                                .indices = mesh.indices,
                                .material = material.index,
                                .first_index = submesh.first_index,
                                .index_count = submesh.index_count,
                                .alpha_mode = material.alpha_mode,
                                .double_sided = material.double_sided,
                                .mirrored = mirrored && !only_shadows},
                      .depth = -center.z,
                      .object = i,
                      .material_slot = submesh.material_slot});
    }
  }
  std::ranges::stable_sort(opaque, {}, &Item::StateKey);
  std::ranges::stable_sort(blended, std::ranges::greater(), &Item::depth);

  DrawList result;
  AddBatches(opaque, result.opaque, result);
  AddBatches(blended, result.blended, result);
  return result;
}

}  // namespace

bool MayBeVisible(const Aabb& box, const Mat4& clip_from_box) {
  if (box.IsEmpty()) return false;
  const Mat4 rows = glm::transpose(clip_from_box);
  // A point is visible if its product with each of these is not negative.
  const std::array planes = {rows[3] + rows[0], rows[3] - rows[0],
                             rows[3] + rows[1], rows[3] - rows[1],
                             rows[3] - rows[2], rows[2]};
  const Vec3 center = box.Center();
  const Vec3 extents = box.Extents();
  return std::ranges::none_of(planes, [&](const Vec4& plane) {
    const Vec3 normal(plane);
    return glm::dot(normal, center) + plane.w +
               glm::dot(glm::abs(normal), extents) <
           0;
  });
}

DrawList BuildDrawList(std::span<const RenderObject> objects,
                       const DrawView& view, DrawSource& source) {
  return BuildList(objects, view, source, false);
}

DrawList BuildShadowList(std::span<const RenderObject> objects,
                         const DrawView& view, DrawSource& source) {
  return BuildList(objects, view, source, true);
}

}  // namespace moengine
