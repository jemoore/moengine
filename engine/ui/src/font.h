// The shapes and widths of letters.

#ifndef MOENGINE_UI_SRC_FONT_H_
#define MOENGINE_UI_SRC_FONT_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "moengine/core/status.h"

// From FreeType. NOLINTBEGIN(readability-identifier-naming)
struct FT_FaceRec_;
struct FT_LibraryRec_;
// NOLINTEND(readability-identifier-naming)

namespace moengine {

struct GlyphImage {
  int width = 0;  // 0 for glyphs without a shape, such as a space.
  int height = 0;
  // From the start of the glyph on the base line to the top left corner. +Y is
  // down.
  int left = 0;
  int top = 0;
  std::vector<uint8_t> coverage;  // Row by row, from the top.
};

// Only for one thread at a time, because FreeType keeps the last glyph.
class Font {
 public:
  static StatusOr<std::unique_ptr<const Font>> Open(std::string file);
  ~Font();
  Font(const Font&) = delete;
  Font& operator=(const Font&) = delete;

  // 0 if the font does not have it, which is also the glyph that shows that.
  int FindGlyph(char32_t character) const;

  // Lengths are for a font of size 1.
  float ascent() const { return ascent_; }    // Above the base line.
  float descent() const { return descent_; }  // Below it, more than 0.
  float line_height() const { return line_height_; }
  float Advance(int glyph) const;
  // Added to the advance of `left` if `right` follows.
  float Kerning(int left, int right) const;

  // `size` is from more than 0 to 4096 pixels. Nothing larger is drawn.
  GlyphImage Draw(int glyph, float size) const;

 private:
  explicit Font(std::string file) : file_(std::move(file)) {}

  const std::string file_;
  FT_LibraryRec_* library_ = nullptr;
  FT_FaceRec_* face_ = nullptr;
  float scale_ = 0;  // From units of the file to a size of 1.
  float ascent_ = 0;
  float descent_ = 0;
  float line_height_ = 0;
};

}  // namespace moengine

#endif  // MOENGINE_UI_SRC_FONT_H_
