#include "font.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>

#include "moengine/ui/font_file.h"
#include "test_fonts.h"

namespace moengine {
namespace {

using testing::HasSubstr;

TEST(FontTest, HasSizes) {
  const auto font = OpenRoboto("Regular");
  // From the tables of the file, whose unit is 1/2048.
  EXPECT_NEAR(font->ascent(), 1900.0f / 2048, 1e-4f);
  EXPECT_NEAR(font->descent(), 500.0f / 2048, 1e-4f);
  EXPECT_NEAR(font->line_height(), 2400.0f / 2048, 1e-4f);
  const int i = font->FindGlyph(U'i');
  const int m = font->FindGlyph(U'm');
  EXPECT_GT(font->Advance(m), 3 * font->Advance(i));
  EXPECT_LT(font->Kerning(font->FindGlyph(U'A'), font->FindGlyph(U'V')), 0);
  EXPECT_EQ(font->Kerning(i, m), 0);
  EXPECT_NE(font->FindGlyph(U'\u00e4'), 0);
  EXPECT_NE(font->FindGlyph(U'\u0416'), 0);
  EXPECT_EQ(font->FindGlyph(U'\u4e2d'), 0);
}

TEST(FontTest, DrawsShapes) {
  const auto font = OpenRoboto("Regular");
  // A bar that stands on the base line.
  const GlyphImage bar = font->Draw(font->FindGlyph(U'I'), 100);
  EXPECT_NEAR(bar.height, 71, 1);
  EXPECT_NEAR(bar.top, -71, 1);
  EXPECT_EQ(bar.top + bar.height, 0);
  EXPECT_LT(bar.width, 15);
  EXPECT_GT(bar.left, 0);
  const auto middle = static_cast<size_t>(bar.width) * 71 / 2;
  EXPECT_EQ(bar.coverage[middle], 255);
  // Half of the size.
  EXPECT_NEAR(font->Draw(font->FindGlyph(U'I'), 50).height, 36, 1);
  EXPECT_EQ(font->Draw(font->FindGlyph(U' '), 100).width, 0);
}

TEST(FontTest, DrawsOpenTypeFonts) {
  const auto font = Font::Open(ReadOpenTypeFont());
  ASSERT_EQ(font.status(), OkStatus());
  const auto expected = OpenRoboto("Regular");
  EXPECT_FLOAT_EQ((*font)->line_height(), expected->line_height());
  for (const char32_t letter : {U'A', U'I', U'o'}) {
    const GlyphImage image = (*font)->Draw((*font)->FindGlyph(letter), 60);
    const GlyphImage other = expected->Draw(expected->FindGlyph(letter), 60);
    EXPECT_EQ(image.left, other.left);
    EXPECT_EQ(image.top, other.top);
    ASSERT_EQ(image.width, other.width);
    ASSERT_EQ(image.height, other.height);
    for (size_t i = 0; i < image.coverage.size(); ++i) {
      // Its points are rounded, and its curves are of another kind.
      EXPECT_NEAR(image.coverage[i], other.coverage[i], 24);
    }
  }
}

TEST(FontTest, DrawsNothingThatIsTooLarge) {
  const auto font = OpenRoboto("Regular");
  const int glyph = font->FindGlyph(U'I');
  EXPECT_GT(font->Draw(glyph, 4096).height, 2500);
  EXPECT_EQ(font->Draw(font->FindGlyph(U'\uffff') + 100'000, 20).width, 0);
}

TEST(CheckFontFileTest, RefusesDamagedFonts) {
  const std::string file = ReadRoboto("Regular");
  EXPECT_EQ(CheckFontFile(file), OkStatus());
  for (const std::string& wrong :
       {std::string(), std::string("hello"), std::string(1000, 'x')}) {
    EXPECT_THAT(CheckFontFile(wrong).message(), HasSubstr("not a TrueType"));
  }
  for (size_t size = 0; size < file.size(); size += 9973) {
    EXPECT_FALSE(CheckFontFile(file.substr(0, size)).ok()) << size;
  }
  // Behind the list of tables, each byte matters, except for a few that only
  // fill gaps.
  for (size_t at = 4; at < file.size(); at += 1009) {
    std::string damaged = file;
    damaged[at] = static_cast<char>(damaged[at] ^ 0x40);
    EXPECT_FALSE(Font::Open(damaged).ok()) << at;
  }
}

TEST(CheckFontFileTest, TablesEndWithTheFile) {
  // Bytes behind the end count as 0, so the checksum would still be right.
  std::string file = ReadRoboto("Regular");
  const auto number = [&](size_t at) {
    uint32_t value = 0;
    for (size_t i = 0; i < 4; ++i) {
      value = value << 8 | static_cast<uint8_t>(file[at + i]);
    }
    return value;
  };
  size_t last = 12;  // The entry of the table that is the last in the file.
  for (size_t entry = 12; entry < 12 + 16 * static_cast<size_t>(file[5]);
       entry += 16) {
    if (number(entry + 8) > number(last + 8)) last = entry;
  }
  const uint32_t size = number(last + 12) + 0x10000;
  for (size_t i = 0; i < 4; ++i) {
    file[last + 12 + i] = static_cast<char>(size >> (24 - 8 * i));
  }
  EXPECT_THAT(CheckFontFile(file).message(), HasSubstr("cut off"));
}

TEST(CheckFontFileTest, NeedsAllTables) {
  std::string file = ReadRoboto("Regular");
  const size_t name = file.find("glyf");
  file.replace(name, 4, "xxxx");
  EXPECT_THAT(CheckFontFile(file).message(), HasSubstr("no table \"glyf\""));
}

}  // namespace
}  // namespace moengine
