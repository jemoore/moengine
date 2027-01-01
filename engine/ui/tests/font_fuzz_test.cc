// Draws with fonts that are wrong on purpose: their checksums are right.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <random>
#include <string>
#include <string_view>

#include "font.h"
#include "fuzz.h"
#include "test_fonts.h"

namespace moengine {
namespace {

uint32_t Number(const std::string& file, size_t at) {
  uint32_t value = 0;
  for (size_t i = 0; i < 4; ++i) {
    value = value << 8 |
            (at + i < file.size() ? static_cast<uint8_t>(file[at + i]) : 0U);
  }
  return value;
}

void SetNumber(std::string& file, size_t at, uint32_t value) {
  for (size_t i = 0; i < 4; ++i) {
    file[at + i] = static_cast<char>(value >> (24 - 8 * i));
  }
}

class FontFuzzTest : public testing::Test {
 protected:
  size_t Below(size_t limit) { return random_() % limit; }

  // Changes numbers in one table, mostly at its beginning, where the structure
  // is described.
  std::string Damage(std::string file) {
    const size_t tables = static_cast<size_t>(static_cast<uint8_t>(file[5]));
    const size_t record = 12 + 16 * Below(tables);
    const size_t offset = Number(file, record + 8);
    const size_t size = Number(file, record + 12);
    if (size == 0) return file;
    for (size_t i = Below(6) + 1; i > 0; --i) {
      const size_t range = Below(2) == 0 ? std::min<size_t>(size, 64) : size;
      const size_t at = offset + Below(range);
      const std::array<uint32_t, 6> values = {
          0, 1, 0x7f, 0x80, 0xff, static_cast<uint32_t>(random_() % 256)};
      file[at] = static_cast<char>(values.at(Below(values.size())));
      if (at + 1 < offset + size && Below(2) == 0) file[at + 1] = file[at];
    }
    uint32_t sum = 0;
    for (size_t at = 0; at < size; at += 4) {
      if (file.compare(record, 4, "head") == 0 && at == 8) continue;
      // Bytes behind the table do not count.
      std::string last =
          file.substr(offset + at, std::min<size_t>(4, size - at));
      last.resize(4);
      sum += Number(last, 0);
    }
    SetNumber(file, record + 4, sum);
    return file;
  }

  // Opens and draws damaged versions of a font.
  void Check(const std::string& original) {
    const int iterations = FuzzIterations(300);
    int accepted = 0;
    for (int i = 0; i < iterations; ++i) {
      const auto font = Font::Open(Damage(original));
      if (!font.ok()) continue;
      ++accepted;
      int last = 0;
      for (const char32_t character :
           std::u32string_view(U"AVIagij%\u00e4\u0416\u1ea4\uffff")) {
        const int glyph = (*font)->FindGlyph(character);
        const float advance = (*font)->Advance(glyph);
        const float kerning = (*font)->Kerning(last, glyph);
        EXPECT_TRUE(std::isfinite(advance + kerning));
        const GlyphImage image = (*font)->Draw(glyph, 40);
        EXPECT_EQ(image.coverage.size(), static_cast<size_t>(image.width) *
                                             static_cast<size_t>(image.height));
        last = glyph;
      }
    }
    std::cout << accepted << " of " << iterations << " fonts were accepted\n";
    EXPECT_GT(accepted, iterations / 10);
  }

  std::mt19937 random_{FuzzSeed(7)};
};

TEST_F(FontFuzzTest, TrueType) { Check(ReadRoboto("Regular")); }

TEST_F(FontFuzzTest, OpenType) { Check(ReadOpenTypeFont()); }

}  // namespace
}  // namespace moengine
