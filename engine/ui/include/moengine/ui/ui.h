// Turns the UI components of a scene into rectangles to draw.

#ifndef MOENGINE_UI_UI_H_
#define MOENGINE_UI_UI_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "moengine/core/log.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/reflect/references.h"
#include "moengine/scene/scene.h"

namespace moengine {

struct UiRect {
  Vec2 min = Vec2(0);  // The top left corner. +Y is down.
  Vec2 max = Vec2(0);

  // The right and the lower edge are not part of it.
  bool Contains(const Vec2& point) const {
    return point.x >= min.x && point.y >= min.y && point.x < max.x &&
           point.y < max.y;
  }
};

struct UiQuad {
  UiRect rect;  // In pixels.
  UiRect uv = {.max = Vec2(1)};
  Color color;
  AssetId texture;        // Multiplied with the color. Nil for only the color.
  bool is_glyph = false;  // Takes its shape from the atlas, and no texture.
};

// How much of each pixel is covered by the shapes of letters.
struct UiAtlas {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> pixels;
};

struct UiFrame {
  std::vector<UiQuad> quads;             // From back to front.
  std::shared_ptr<const UiAtlas> atlas;  // The same one while nothing is new.
};

// Not thread-safe.
class Ui {
 public:
  using AssetLoader = std::function<StatusOr<std::string>(const AssetId&)>;

  struct Options {
    Logger* logger = nullptr;  // Required. Must outlive this.
    AssetLoader load_asset;    // Required. For fonts.
    // Of the image with all letters, in pixels to each side.
    uint32_t atlas_size = 2048;
  };

  explicit Ui(Options options);
  ~Ui();
  Ui(const Ui&) = delete;
  Ui& operator=(const Ui&) = delete;

  // For a screen with `size` pixels. Elements are drawn in the order of the
  // hierarchy, and the image of an entity behind its text.
  UiFrame Draw(const Scene& scene, const Vec2& size);

  // Where the element of an entity is. Around both, if it has a text and an
  // image. Nothing if it has none.
  std::optional<UiRect> BoundsOf(const Scene& scene, Entity entity,
                                 const Vec2& size);

  // Reads a font again when it is next used, after its file has changed.
  void ForgetFont(const AssetId& font);

 private:
  class Impl;
  const std::unique_ptr<Impl> impl_;
};

}  // namespace moengine

#endif  // MOENGINE_UI_UI_H_
