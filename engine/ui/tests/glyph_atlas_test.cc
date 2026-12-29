#include "glyph_atlas.h"

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

#include "test_fonts.h"

namespace moengine {
namespace {

TEST(GlyphAtlasTest, KeepsShapesApart) {
  const auto font = OpenRoboto("Regular");
  constexpr uint32_t kSize = 256;
  GlyphAtlas atlas(kSize);
  std::vector<int> used(size_t{kSize} * kSize);
  for (char32_t character = U'!'; character <= U'~'; ++character) {
    const int index = font->FindGlyph(character);
    const GlyphAtlas::Glyph* const glyph = atlas.Find(*font, index, 24);
    ASSERT_NE(glyph, nullptr) << static_cast<int>(character);
    const GlyphImage image = font->Draw(index, 24);
    EXPECT_EQ(glyph->size, Vec2(image.width, image.height));
    EXPECT_EQ(glyph->offset, Vec2(image.left, image.top));
    const auto left = static_cast<size_t>(std::lround(glyph->uv_min.x * kSize));
    const auto top = static_cast<size_t>(std::lround(glyph->uv_min.y * kSize));
    EXPECT_EQ((glyph->uv_max - glyph->uv_min) * float{kSize}, glyph->size);
    const auto pixels = atlas.image();
    for (size_t y = 0; y < static_cast<size_t>(image.height); ++y) {
      for (size_t x = 0; x < static_cast<size_t>(image.width); ++x) {
        const size_t at = (top + y) * kSize + left + x;
        EXPECT_EQ(used[at]++, 0);
        ASSERT_EQ(pixels->pixels[at],
                  image.coverage[y * static_cast<size_t>(image.width) + x]);
      }
    }
  }
}

TEST(GlyphAtlasTest, TheImageOnlyChangesWithNewShapes) {
  const auto font = OpenRoboto("Regular");
  GlyphAtlas atlas(256);
  atlas.Find(*font, font->FindGlyph(U'a'), 20);
  const auto image = atlas.image();
  atlas.Find(*font, font->FindGlyph(U'a'), 20);
  atlas.Find(*font, font->FindGlyph(U' '), 20);
  EXPECT_EQ(atlas.image(), image);
  atlas.Find(*font, font->FindGlyph(U'a'), 21);
  EXPECT_NE(atlas.image(), image);
}

TEST(GlyphAtlasTest, CanBeFull) {
  const auto font = OpenRoboto("Regular");
  GlyphAtlas atlas(64);
  const int glyph = font->FindGlyph(U'm');
  EXPECT_EQ(atlas.Find(*font, glyph, 200), nullptr);
  int count = 0;
  while (atlas.Find(*font, glyph, 20 + static_cast<float>(count) / 100)) {
    ++count;
  }
  EXPECT_GE(count, 4);
  EXPECT_NE(atlas.Find(*font, glyph, 20), nullptr);  // Is there already.
  atlas.Clear();
  EXPECT_NE(atlas.Find(*font, glyph, 30), nullptr);
}

}  // namespace
}  // namespace moengine
