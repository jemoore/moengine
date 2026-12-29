// Collects the shapes of letters in one image.

#ifndef MOENGINE_UI_SRC_GLYPH_ATLAS_H_
#define MOENGINE_UI_SRC_GLYPH_ATLAS_H_

#include <cstdint>
#include <map>
#include <memory>
#include <tuple>

#include "font.h"
#include "moengine/core/math.h"
#include "moengine/ui/ui.h"

namespace moengine {

class GlyphAtlas {
 public:
  explicit GlyphAtlas(uint32_t size);

  struct Glyph {
    Vec2 offset = Vec2(0);  // As in GlyphImage, in pixels.
    Vec2 size = Vec2(0);    // 0 if there is nothing to draw.
    Vec2 uv_min = Vec2(0);
    Vec2 uv_max = Vec2(0);
  };
  // Draws the glyph if this is the first time. Null if there is no room. Valid
  // until Clear.
  const Glyph* Find(const Font& font, int glyph, float size);

  void Clear();

  // Everything that was drawn so far. The same object until that changes.
  std::shared_ptr<const UiAtlas> image();

 private:
  // Where the next glyph goes: rows of glyphs, each as high as its highest.
  struct Place {
    uint32_t x = 1;
    uint32_t y = 1;
    uint32_t row_height = 0;
  };

  UiAtlas atlas_;
  Place next_;
  std::map<std::tuple<const Font*, int, float>, Glyph> glyphs_;
  std::shared_ptr<const UiAtlas> image_;  // Null if it is outdated.
};

}  // namespace moengine

#endif  // MOENGINE_UI_SRC_GLYPH_ATLAS_H_
