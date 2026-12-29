// Decides what to draw from a point of view, and in which order.

#ifndef MOENGINE_RENDERER_SRC_DRAW_LIST_H_
#define MOENGINE_RENDERER_SRC_DRAW_LIST_H_

#include <cstdint>
#include <span>
#include <vector>

#include "moengine/assets/material.h"
#include "moengine/assets/mesh.h"
#include "moengine/core/math.h"
#include "moengine/reflect/references.h"
#include "moengine/renderer/render_scene.h"

namespace nvrhi {
class IBuffer;
}  // namespace nvrhi

namespace moengine {

// What BuildDrawList needs to know about assets. The indices identify them, and
// are chosen by the DrawSource.
struct DrawMesh {
  uint32_t index = 0;
  std::span<const Submesh> submeshes;  // Empty while it is not loaded.
  // Must stay valid until the frame is recorded.
  nvrhi::IBuffer* vertices = nullptr;
  nvrhi::IBuffer* indices = nullptr;
};
struct DrawMaterial {
  uint32_t index = 0;
  AlphaMode alpha_mode = AlphaMode::kOpaque;
  bool double_sided = false;
};

class DrawSource {
 public:
  virtual ~DrawSource() = default;
  // The result must stay valid until BuildDrawList returns.
  virtual DrawMesh FindMesh(const AssetId& id) = 0;
  // `id` is nil for the default material.
  virtual DrawMaterial FindMaterial(const AssetId& id) = 0;
};

// Draws the same part of a mesh with the same material one or more times.
struct DrawBatch {
  uint32_t mesh = 0;
  // Passes take these from here and not from the mesh, so that an object can
  // later have vertices of its own, such as those of an animated character.
  nvrhi::IBuffer* vertices = nullptr;
  nvrhi::IBuffer* indices = nullptr;
  uint32_t material = 0;
  uint32_t first_index = 0;
  uint32_t index_count = 0;
  AlphaMode alpha_mode = AlphaMode::kOpaque;
  bool double_sided = false;
  // The scale turns the mesh inside out, so front faces are clockwise.
  bool mirrored = false;
  // In DrawList::instances.
  uint32_t first_instance = 0;
  uint32_t instance_count = 0;

  friend bool operator==(const DrawBatch&, const DrawBatch&) = default;
};

struct DrawList {
  // In an order that needs few changes of state.
  std::vector<DrawBatch> opaque;  // Also AlphaMode::kMask.
  // From back to front.
  std::vector<DrawBatch> blended;
  std::vector<uint32_t> instances;  // Indices of objects.
  // Which material slot of the object is drawn, for each of `instances`.
  std::vector<uint32_t> material_slots;
};

struct DrawView {
  Mat4 view_from_world = Mat4(1);
  Mat4 clip_from_view = Mat4(1);  // With reversed depth.
};

// Leaves out what is certainly outside the view. Where the order does not
// matter otherwise, that of the objects decides, so equal calls give equal
// results.
DrawList BuildDrawList(std::span<const RenderObject> objects,
                       const DrawView& view, DrawSource& source);

// What casts shadows, seen from a light. Everything is in `opaque`. Since only
// depth matters there, materials that are not AlphaMode::kMask are all given as
// material 0, and the sides of surfaces as if they did not matter. Blended
// materials cast no shadow.
DrawList BuildShadowList(std::span<const RenderObject> objects,
                         const DrawView& view, DrawSource& source);

// Whether `box`, in the space that `clip_from_box` starts from, may be visible.
// Never wrong if it is, but may also return true for a box near a corner.
bool MayBeVisible(const Aabb& box, const Mat4& clip_from_box);

}  // namespace moengine

#endif  // MOENGINE_RENDERER_SRC_DRAW_LIST_H_
