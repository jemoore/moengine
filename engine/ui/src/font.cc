#include "font.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <string_view>
#include <utility>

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

}  // namespace

Status CheckFontFile(std::string_view file) {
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

StatusOr<std::unique_ptr<const Font>> Font::Open(std::string file) {
  MO_RETURN_IF_ERROR(CheckFontFile(file));
  std::unique_ptr<Font> font(new Font(std::move(file)));
  const auto* const data =
      reinterpret_cast<const unsigned char*>(font->file_.data());
  if (stbtt_InitFont(&font->info_, data, 0) == 0) {
    return Invalid("the font has a kind that is not supported");
  }
  int ascent = 0;
  int descent = 0;
  int gap = 0;
  stbtt_GetFontVMetrics(&font->info_, &ascent, &descent, &gap);
  font->scale_ = stbtt_ScaleForMappingEmToPixels(&font->info_, 1);
  font->ascent_ = static_cast<float>(ascent) * font->scale_;
  font->descent_ = static_cast<float>(-descent) * font->scale_;
  font->line_height_ =
      static_cast<float>(ascent - descent + gap) * font->scale_;
  // Not true for numbers that are not finite either.
  if (!(font->scale_ > 0 && font->scale_ < 1 && font->line_height_ > 0 &&
        font->line_height_ < 100)) {
    return Invalid("the font has a wrong size");
  }
  return font;
}

int Font::FindGlyph(char32_t character) const {
  return stbtt_FindGlyphIndex(&info_, static_cast<int>(character));
}

float Font::Advance(int glyph) const {
  int advance = 0;
  stbtt_GetGlyphHMetrics(&info_, glyph, &advance, nullptr);
  return static_cast<float>(advance) * scale_;
}

float Font::Kerning(int left, int right) const {
  return static_cast<float>(stbtt_GetGlyphKernAdvance(&info_, left, right)) *
         scale_;
}

GlyphImage Font::Draw(int glyph, float size) const {
  const float scale = scale_ * size;
  int left = 0;
  int top = 0;
  int right = 0;
  int bottom = 0;
  stbtt_GetGlyphBitmapBox(&info_, glyph, scale, scale, &left, &top, &right,
                          &bottom);
  GlyphImage image{.width = std::max(right - left, 0),
                   .height = std::max(bottom - top, 0),
                   .left = left,
                   .top = top,
                   .coverage = {}};
  if (image.width == 0 || image.height == 0) return {};
  // A wrong font could ask for any amount.
  constexpr int kMaxExtent = 4096;
  if (image.width > kMaxExtent || image.height > kMaxExtent) return {};
  image.coverage.resize(static_cast<size_t>(image.width) *
                        static_cast<size_t>(image.height));
  stbtt_MakeGlyphBitmap(&info_, image.coverage.data(), image.width,
                        image.height, image.width, scale, scale, glyph);
  return image;
}

}  // namespace moengine
