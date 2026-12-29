#include "text_layout.h"

#include <gtest/gtest.h>

#include <string>

#include "test_fonts.h"

namespace moengine {
namespace {

TEST(DecodeUtf8Test, ReadsCharacters) {
  EXPECT_EQ(DecodeUtf8(""), U"");
  EXPECT_EQ(DecodeUtf8("a\xc3\xa4\xe2\x82\xac\xf0\x9f\x8e\xae"),
            U"a\u00e4\u20ac\U0001f3ae");
}

TEST(DecodeUtf8Test, ReplacesWrongBytes) {
  EXPECT_EQ(DecodeUtf8("a\xff z"), U"a\ufffd z");
  EXPECT_EQ(DecodeUtf8("\x80"), U"\ufffd");
  EXPECT_EQ(DecodeUtf8("\xe2\x82"), U"\ufffd");      // Cut off.
  EXPECT_EQ(DecodeUtf8("\xe2z"), U"\ufffdz");        // The next one is fine.
  EXPECT_EQ(DecodeUtf8("\xc0\x80"), U"\ufffd");      // Longer than needed.
  EXPECT_EQ(DecodeUtf8("\xed\xa0\x80"), U"\ufffd");  // Half of a pair.
  EXPECT_EQ(DecodeUtf8("\xf4\x90\x80\x80"), U"\ufffd");  // Too large.
}

class LayOutTextTest : public testing::Test {
 protected:
  TextLayout LayOut(const std::string& text, UiAlign align = UiAlign::kLeft) {
    return LayOutText(text, {&*regular_, &*bold_}, 100, align);
  }
  float Width(char32_t character) const {
    return regular_->Advance(regular_->FindGlyph(character)) * 100;
  }

  const std::unique_ptr<const Font> regular_ = OpenRoboto("Regular");
  const std::unique_ptr<const Font> bold_ = OpenRoboto("Bold");
};

TEST_F(LayOutTextTest, PlacesLetters) {
  EXPECT_EQ(LayOut("").size, Vec2(0));
  const TextLayout layout = LayOut("im");
  ASSERT_EQ(layout.glyphs.size(), 2);
  EXPECT_EQ(layout.glyphs[0].position, Vec2(0, regular_->ascent() * 100));
  EXPECT_FLOAT_EQ(layout.glyphs[1].position.x, Width(U'i'));
  EXPECT_FLOAT_EQ(layout.size.x, Width(U'i') + Width(U'm'));
  EXPECT_FLOAT_EQ(layout.size.y, regular_->line_height() * 100);
  EXPECT_LT(LayOut("AV").size.x, Width(U'A') + Width(U'V') - 1);
  EXPECT_GT(LayOut("i ").size.x, LayOut("i").size.x);
}

TEST_F(LayOutTextTest, BreaksLines) {
  const TextLayout layout = LayOut("m\r\n\ni\n");
  ASSERT_EQ(layout.glyphs.size(), 2);
  EXPECT_FLOAT_EQ(layout.size.x, Width(U'm'));
  EXPECT_FLOAT_EQ(layout.size.y, 4 * regular_->line_height() * 100);
  EXPECT_FLOAT_EQ(layout.glyphs[1].position.y - layout.glyphs[0].position.y,
                  2 * regular_->line_height() * 100);
  EXPECT_EQ(layout.glyphs[1].position.x, 0);
  const float space = Width(U'm') - Width(U'i');
  EXPECT_FLOAT_EQ(LayOut("m\ni", UiAlign::kCenter).glyphs[1].position.x,
                  space / 2);
  EXPECT_FLOAT_EQ(LayOut("m\ni", UiAlign::kRight).glyphs[1].position.x, space);
  EXPECT_EQ(LayOut("m\ni", UiAlign::kRight).glyphs[0].position.x, 0);
}

TEST_F(LayOutTextTest, TabsMakeColumns) {
  const float tab = 4 * Width(U' ');
  EXPECT_FLOAT_EQ(LayOut("i\ti").glyphs[1].position.x, tab);
  EXPECT_FLOAT_EQ(LayOut("\ti").glyphs[0].position.x, tab);
  EXPECT_FLOAT_EQ(LayOut("\t\ti").glyphs[0].position.x, 2 * tab);
  EXPECT_FLOAT_EQ(LayOut("mm\ti").glyphs[2].position.x, 2 * tab);
}

TEST_F(LayOutTextTest, MissingLettersComeFromTheOtherFont) {
  // Both fonts lack this one. It is shown by the first.
  TextLayout layout = LayOut("\xe4\xb8\xad");
  ASSERT_EQ(layout.glyphs.size(), 1);
  EXPECT_EQ(layout.glyphs[0].font, &*regular_);
  EXPECT_EQ(layout.glyphs[0].glyph, 0);
  // The end of what the smaller font has.
  const auto condensed = OpenRoboto("Black");
  layout = LayOutText("a", {&*condensed, &*regular_}, 100, UiAlign::kLeft);
  EXPECT_EQ(layout.glyphs[0].font, &*condensed);
}

}  // namespace
}  // namespace moengine
