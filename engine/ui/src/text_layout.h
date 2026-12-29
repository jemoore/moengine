// Places the letters of a text.

#ifndef MOENGINE_UI_SRC_TEXT_LAYOUT_H_
#define MOENGINE_UI_SRC_TEXT_LAYOUT_H_

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "font.h"
#include "moengine/core/math.h"
#include "moengine/ui/components.h"

namespace moengine {

// Wrong bytes become U+FFFD, which is shown as a question mark in a diamond.
std::u32string DecodeUtf8(std::string_view text);

struct PlacedGlyph {
  const Font* font = nullptr;
  int glyph = 0;
  Vec2 position = Vec2(0);  // Of its start on the base line.
};

struct TextLayout {
  Vec2 size = Vec2(0);  // From the corner at the top left, which is at 0.
  std::vector<PlacedGlyph> glyphs;
};

// Letters come from the first of the fonts that has them. The height of lines
// is that of `fonts[0]`.
TextLayout LayOutText(std::string_view text,
                      const std::array<const Font*, 2>& fonts, float size,
                      UiAlign align);

}  // namespace moengine

#endif  // MOENGINE_UI_SRC_TEXT_LAYOUT_H_
