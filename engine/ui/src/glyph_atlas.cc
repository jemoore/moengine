#include "glyph_atlas.h"

#include <algorithm>

namespace moengine {

GlyphAtlas::GlyphAtlas(uint32_t size)
    : atlas_{.width = size,
             .height = size,
             .pixels = std::vector<uint8_t>(size_t{size} * size)} {}

const GlyphAtlas::Glyph* GlyphAtlas::Find(const Font& font, int glyph,
                                          float size) {
  const std::tuple key(&font, glyph, size);
  const auto it = glyphs_.find(key);
  if (it != glyphs_.end()) return &it->second;

  const GlyphImage image = font.Draw(glyph, size);
  if (image.width == 0) return &glyphs_[key];
  const auto width = static_cast<uint32_t>(image.width);
  const auto height = static_cast<uint32_t>(image.height);
  // One empty pixel between glyphs, so that none shows at the edge of another.
  Place place = next_;
  if (place.x + width + 1 > atlas_.width) {
    place = {.x = 1, .y = place.y + place.row_height + 1};
  }
  if (place.x + width + 1 > atlas_.width ||
      place.y + height + 1 > atlas_.height) {
    return nullptr;
  }
  for (uint32_t y = 0; y < height; ++y) {
    std::copy_n(&image.coverage[size_t{y} * width], width,
                &atlas_.pixels[size_t{place.y + y} * atlas_.width + place.x]);
  }
  const auto extent = static_cast<float>(atlas_.width);
  const Vec2 corner(place.x, place.y);
  const Vec2 pixels(width, height);
  next_ = {.x = place.x + width + 1,
           .y = place.y,
           .row_height = std::max(place.row_height, height)};
  image_ = nullptr;
  return &(glyphs_[key] = {.offset = Vec2(image.left, image.top),
                           .size = pixels,
                           .uv_min = corner / extent,
                           .uv_max = (corner + pixels) / extent});
}

void GlyphAtlas::Clear() {
  std::ranges::fill(atlas_.pixels, uint8_t{0});
  next_ = {};
  glyphs_.clear();
  image_ = nullptr;
}

std::shared_ptr<const UiAtlas> GlyphAtlas::image() {
  if (!image_) image_ = std::make_shared<const UiAtlas>(atlas_);
  return image_;
}

}  // namespace moengine
