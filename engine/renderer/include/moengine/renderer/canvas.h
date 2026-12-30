// A picture made of triangles, for the windows of tools: panels that show
// images, assets and scenes. Independent of any library for user interfaces.

#ifndef MOENGINE_RENDERER_CANVAS_H_
#define MOENGINE_RENDERER_CANVAS_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <variant>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/reflect/references.h"
#include "moengine/renderer/render_scene.h"

namespace moengine {

struct CanvasVertex {
  Vec2 position;  // In the space of Canvas::size. +Y is down.
  Vec2 uv;
  // sRGB with a separate alpha, as 0xAABBGGRR.
  uint32_t color = 0xffffffff;
};
static_assert(sizeof(CanvasVertex) == 20);

// Pixels as in CanvasVertex::color. Never changed: a change is a new image.
struct CanvasImage {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint32_t> pixels;  // By rows, from the top.
};

// A scene to show somewhere in the canvas.
struct CanvasView {
  // Without a camera, the view is black. Its overlay is drawn, too.
  RenderScene scene;
  uint32_t width = 0;  // In pixels, up to kMaxRenderSize.
  uint32_t height = 0;
};

// What triangles are filled with, multiplied with their color: nothing, an
// image, a texture asset, or Canvas::views[index].
struct CanvasViewIndex {
  size_t index = 0;
  friend bool operator==(const CanvasViewIndex&,
                         const CanvasViewIndex&) = default;
};
using CanvasSource =
    std::variant<std::monostate, std::shared_ptr<const CanvasImage>, AssetId,
                 CanvasViewIndex>;

// Triangles, from back to front.
struct CanvasDraw {
  Vec2 clip_min = Vec2(0);  // Nothing outside of this rectangle is drawn.
  Vec2 clip_max = Vec2(0);
  CanvasSource source;
  uint32_t first_index = 0;  // In Canvas::indices.
  uint32_t index_count = 0;  // Three for each triangle.
};

struct Canvas {
  // The canvas is stretched to the size of the target.
  Vec2 size = Vec2(0);
  std::vector<CanvasVertex> vertices;
  std::vector<uint32_t> indices;  // In `vertices`.
  std::vector<CanvasDraw> draws;
  std::vector<CanvasView> views;
};

}  // namespace moengine

#endif  // MOENGINE_RENDERER_CANVAS_H_
