#include "text_layout.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace moengine {
namespace {

constexpr char32_t kReplacement = 0xfffd;
constexpr float kSpacesPerTab = 4;

struct Line {
  size_t first = 0;  // Of the glyphs.
  float width = 0;
};

}  // namespace

std::u32string DecodeUtf8(std::string_view text) {
  std::u32string result;
  result.reserve(text.size());
  size_t i = 0;
  while (i < text.size()) {
    const auto byte = static_cast<uint8_t>(text[i++]);
    if (byte < 0x80) {
      result += static_cast<char32_t>(byte);
      continue;
    }
    size_t more = 0;
    char32_t smallest = 0;
    char32_t value = 0;
    if ((byte & 0xe0) == 0xc0) {
      more = 1;
      smallest = 0x80;
      value = byte & 0x1f;
    } else if ((byte & 0xf0) == 0xe0) {
      more = 2;
      smallest = 0x800;
      value = byte & 0x0f;
    } else if ((byte & 0xf8) == 0xf0) {
      more = 3;
      smallest = 0x10000;
      value = byte & 0x07;
    } else {
      result += kReplacement;
      continue;
    }
    bool complete = true;
    for (; more > 0; --more) {
      if (i >= text.size() || (static_cast<uint8_t>(text[i]) & 0xc0) != 0x80) {
        complete = false;
        break;
      }
      value = value << 6 | (static_cast<uint8_t>(text[i++]) & 0x3f);
    }
    const bool is_surrogate = value >= 0xd800 && value < 0xe000;
    const bool is_valid =
        complete && value >= smallest && value <= 0x10ffff && !is_surrogate;
    result += is_valid ? value : kReplacement;
  }
  return result;
}

TextLayout LayOutText(std::string_view text,
                      const std::array<const Font*, 2>& fonts, float size,
                      UiAlign align) {
  TextLayout layout;
  if (text.empty()) return layout;
  const Font& main = *fonts[0];
  const float line_height = main.line_height() * size;
  std::vector<Line> lines = {{}};
  Vec2 pen(0, main.ascent() * size);
  const PlacedGlyph* last = nullptr;
  const std::u32string characters = DecodeUtf8(text);
  // So that `last` stays valid.
  layout.glyphs.reserve(characters.size());
  for (const char32_t character : characters) {
    if (character == U'\n') {
      lines.push_back({.first = layout.glyphs.size()});
      pen = {0, pen.y + line_height};
      last = nullptr;
      continue;
    }
    if (character == U'\t') {
      const float tab =
          main.Advance(main.FindGlyph(U' ')) * size * kSpacesPerTab;
      if (tab > 0) pen.x = (std::floor(pen.x / tab + 0.001f) + 1) * tab;
      lines.back().width = pen.x;
      last = nullptr;
      continue;
    }
    if (character < U' ') continue;  // Such as the \r of Windows.
    PlacedGlyph glyph{.font = fonts[0],
                      .glyph = fonts[0]->FindGlyph(character)};
    if (glyph.glyph == 0) {
      const int other = fonts[1]->FindGlyph(character);
      if (other != 0) glyph = {.font = fonts[1], .glyph = other};
    }
    if (last && last->font == glyph.font) {
      pen.x += glyph.font->Kerning(last->glyph, glyph.glyph) * size;
    }
    glyph.position = pen;
    pen.x += glyph.font->Advance(glyph.glyph) * size;
    lines.back().width = pen.x;
    last = &layout.glyphs.emplace_back(glyph);
  }

  for (const Line& line : lines) {
    layout.size.x = std::max(layout.size.x, line.width);
  }
  layout.size.y = line_height * static_cast<float>(lines.size());
  const float share = align == UiAlign::kLeft     ? 0.0f
                      : align == UiAlign::kCenter ? 0.5f
                                                  : 1.0f;
  for (size_t i = 0; i < lines.size(); ++i) {
    const size_t end =
        i + 1 < lines.size() ? lines[i + 1].first : layout.glyphs.size();
    const float shift = (layout.size.x - lines[i].width) * share;
    for (size_t glyph = lines[i].first; glyph < end; ++glyph) {
      layout.glyphs[glyph].position.x += shift;
    }
  }
  return layout;
}

}  // namespace moengine
