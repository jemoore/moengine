#include "icons.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "moengine/assets/texture.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;

std::string Png(uint32_t width, uint32_t height) {
  const std::vector<uint8_t> pixels(size_t{width} * height * 4, 200);
  return *EncodePng(width, height, pixels);
}

TEST(IconsTest, MakesAllSmallerSizes) {
  const auto image = DecodeIcon(Png(600, 600));
  ASSERT_EQ(image.status(), OkStatus());
  const auto icon = MakeIcon(*image);
  ASSERT_EQ(icon.status(), OkStatus());
  std::vector<uint32_t> sizes;
  for (const IconImage& entry : *icon) {
    sizes.push_back(entry.size);
    const auto decoded = DecodeImage(entry.png);
    ASSERT_EQ(decoded.status(), OkStatus());
    EXPECT_EQ(decoded->width, entry.size);
    EXPECT_EQ(decoded->height, entry.size);
    EXPECT_EQ(static_cast<uint8_t>(decoded->pixels[0]), 200);
  }
  EXPECT_THAT(sizes, ElementsAre(512, 256, 128, 64, 48, 32, 16));
}

TEST(IconsTest, RefusesOthers) {
  EXPECT_THAT(DecodeIcon(Png(255, 255)).status().message(),
              HasSubstr("at least 256 x 256"));
  EXPECT_THAT(DecodeIcon(Png(512, 511)).status().message(),
              HasSubstr("has 512 x 511"));
  EXPECT_FALSE(DecodeIcon("no image").ok());
}

TEST(IconsTest, EncodesFilesForMacs) {
  // The smallest size has no name there.
  const std::string file =
      EncodeIcns({{.size = 256, .png = "large"}, {.size = 16, .png = "-"}});
  const std::string entry = std::string("\0\0\0\x0D", 4) + "large";
  EXPECT_EQ(file, "icns" + std::string("\0\0\0\x22", 4) + "ic08" + entry +
                      "ic13" + entry);
}

TEST(IconsTest, MakesATextureForTheWindow) {
  const auto icon = DecodeTexture(EncodeWindowIcon(*DecodeIcon(Png(300, 300))));
  ASSERT_EQ(icon.status(), OkStatus());
  EXPECT_EQ(icon->width, 256);
  EXPECT_EQ(icon->mips.size(), 9);
}

}  // namespace
}  // namespace moengine
