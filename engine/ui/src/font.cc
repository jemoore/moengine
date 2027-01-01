#include "font.h"

#include <freetype/freetype.h>
#include <freetype/ftadvanc.h>
#include <freetype/ftoutln.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <string_view>
#include <utility>

#include "moengine/core/check.h"
#include "moengine/ui/font_file.h"

namespace moengine {
namespace {

Status Invalid(std::string message) {
  return Status(StatusCode::kInvalidArgument, std::move(message));
}

// Numbers in fonts begin with the highest byte. Bytes after the end are 0.
uint32_t ReadNumber(std::string_view file, size_t offset, size_t bytes) {
  uint32_t value = 0;
  for (size_t i = 0; i < bytes; ++i) {
    const size_t at = offset + i;
    value = value << 8 |
            (at < file.size() ? static_cast<uint8_t>(file[at]) : uint32_t{0});
  }
  return value;
}

// Whether the list of tables and all checksums are right. This finds files that
// were damaged by accident, which FreeType would draw with wrong shapes.
Status CheckTables(std::string_view file) {
  constexpr size_t kHeaderSize = 12;
  constexpr size_t kRecordSize = 16;
  const uint32_t version = ReadNumber(file, 0, 4);
  if (file.size() < kHeaderSize ||
      (version != 0x00010000 && !file.starts_with("true") &&
       !file.starts_with("OTTO"))) {
    return Invalid("not a TrueType or OpenType font");
  }
  const size_t tables = ReadNumber(file, 4, 2);
  if (file.size() < kHeaderSize + tables * kRecordSize) {
    return Invalid("the font is cut off");
  }
  std::vector<std::string_view> names;
  names.reserve(tables);
  for (size_t i = 0; i < tables; ++i) {
    const size_t record = kHeaderSize + i * kRecordSize;
    const std::string_view name = file.substr(record, 4);
    const size_t offset = ReadNumber(file, record + 8, 4);
    const size_t size = ReadNumber(file, record + 12, 4);
    if (offset > file.size() || size > file.size() - offset) {
      return Invalid("the font is cut off");
    }
    uint32_t sum = 0;
    for (size_t at = 0; at < size; at += 4) {
      // This number depends on all others and is not part of the sum.
      if (name == "head" && at == 8) continue;
      sum += ReadNumber(file.substr(0, offset + size), offset + at, 4);
    }
    if (sum != ReadNumber(file, record + 4, 4)) {
      return Invalid(std::format("the font is damaged in table {}", i));
    }
    names.push_back(name);
  }
  const bool is_open_type = file.starts_with("OTTO");
  for (const std::string_view needed :
       {std::string_view("cmap"), std::string_view("head"),
        std::string_view("hhea"), std::string_view("hmtx"),
        std::string_view("maxp"),
        std::string_view(is_open_type ? "CFF " : "glyf"),
        std::string_view(is_open_type ? "CFF " : "loca")}) {
    if (std::ranges::find(names, needed) == names.end()) {
      return Invalid(std::format("the font has no table \"{}\"", needed));
    }
  }
  return OkStatus();
}

}  // namespace

Status CheckFontFile(std::string_view file) {
  return Font::Open(std::string(file)).status();
}

StatusOr<std::unique_ptr<const Font>> Font::Open(std::string file) {
  MO_RETURN_IF_ERROR(CheckTables(file));
  std::unique_ptr<Font> font(new Font(std::move(file)));
  // One for each font, so that fonts can be used in different threads.
  if (FT_Init_FreeType(&font->library_) != 0) {
    return Status(StatusCode::kResourceExhausted, "not enough memory");
  }
  const auto* const data = reinterpret_cast<const FT_Byte*>(font->file_.data());
  if (FT_New_Memory_Face(font->library_, data,
                         static_cast<FT_Long>(font->file_.size()), 0,
                         &font->face_) != 0 ||
      !FT_IS_SCALABLE(font->face_)) {
    return Invalid("the font has a kind that is not supported");
  }
  const FT_FaceRec& face = *font->face_;
  if (face.units_per_EM == 0) return Invalid("the font has a wrong size");
  font->scale_ = 1 / static_cast<float>(face.units_per_EM);
  font->ascent_ = static_cast<float>(face.ascender) * font->scale_;
  font->descent_ = static_cast<float>(-face.descender) * font->scale_;
  font->line_height_ = static_cast<float>(face.height) * font->scale_;
  if (font->line_height_ <= 0 || font->line_height_ >= 100) {
    return Invalid("the font has a wrong size");
  }
  return font;
}

Font::~Font() {
  if (face_) FT_Done_Face(face_);
  if (library_) FT_Done_FreeType(library_);
}

int Font::FindGlyph(char32_t character) const {
  return static_cast<int>(FT_Get_Char_Index(face_, character));
}

float Font::Advance(int glyph) const {
  FT_Fixed advance = 0;
  if (FT_Get_Advance(face_, static_cast<FT_UInt>(glyph), FT_LOAD_NO_SCALE,
                     &advance) != 0) {
    return 0;
  }
  return static_cast<float>(advance) * scale_;
}

float Font::Kerning(int left, int right) const {
  FT_Vector distance = {};
  if (FT_Get_Kerning(face_, static_cast<FT_UInt>(left),
                     static_cast<FT_UInt>(right), FT_KERNING_UNSCALED,
                     &distance) != 0) {
    return 0;
  }
  return static_cast<float>(distance.x) * scale_;
}

GlyphImage Font::Draw(int glyph, float size) const {
  // FreeType counts in 1/64 of a pixel, with +Y up.
  constexpr FT_Pos kUnit = 64;
  constexpr FT_Pos kMaxExtent = 4096;
  MO_CHECK(size > 0 && size <= kMaxExtent, "no size for a font");
  const auto height = static_cast<FT_F26Dot6>(std::lround(size * kUnit));
  if (FT_Set_Char_Size(face_, 0, height, 72, 72) != 0 ||
      FT_Load_Glyph(face_, static_cast<FT_UInt>(glyph),
                    FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) != 0 ||
      face_->glyph->format != FT_GLYPH_FORMAT_OUTLINE) {
    return {};
  }
  FT_Outline& outline = face_->glyph->outline;
  FT_BBox box = {};
  FT_Outline_Get_CBox(&outline, &box);
  // A wrong font could ask for any amount.
  constexpr FT_Pos kLimit = kMaxExtent * kUnit;
  if (box.xMin < -kLimit || box.yMin < -kLimit || box.xMax > kLimit ||
      box.yMax > kLimit) {
    return {};
  }
  const auto floor = [](FT_Pos value) {
    return static_cast<int>(value >= 0 ? value / kUnit
                                       : -((kUnit - 1 - value) / kUnit));
  };
  const auto ceil = [&](FT_Pos value) { return -floor(-value); };
  const int left = floor(box.xMin);
  const int bottom = floor(box.yMin);
  const int top = ceil(box.yMax);
  GlyphImage image{.width = ceil(box.xMax) - left,
                   .height = top - bottom,
                   .left = left,
                   .top = -top,
                   .coverage = {}};
  if (image.width <= 0 || image.height <= 0 || image.width > kMaxExtent ||
      image.height > kMaxExtent) {
    return {};
  }
  image.coverage.resize(static_cast<size_t>(image.width) *
                        static_cast<size_t>(image.height));
  FT_Outline_Translate(&outline, -left * kUnit, -bottom * kUnit);
  FT_Bitmap bitmap = {};
  bitmap.rows = static_cast<unsigned int>(image.height);
  bitmap.width = static_cast<unsigned int>(image.width);
  bitmap.pitch = image.width;  // From the top down.
  bitmap.buffer = image.coverage.data();
  bitmap.num_grays = 256;
  bitmap.pixel_mode = FT_PIXEL_MODE_GRAY;
  if (FT_Outline_Get_Bitmap(library_, &outline, &bitmap) != 0) return {};
  return image;
}

}  // namespace moengine
