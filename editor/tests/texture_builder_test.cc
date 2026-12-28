#include "moengine/editor/texture_builder.h"

#include <gtest/gtest.h>

#include <array>
#include <initializer_list>
#include <string>

namespace moengine {
namespace {

using Pixel = std::array<int, 4>;

DecodedImage MakeImage(uint32_t width, uint32_t height,
                       std::initializer_list<Pixel> pixels) {
  DecodedImage image{.width = width, .height = height, .pixels = {}};
  for (const Pixel& pixel : pixels) {
    for (const int channel : pixel) image.pixels += static_cast<char>(channel);
  }
  return image;
}

DecodedImage Uniform(uint32_t width, uint32_t height, const Pixel& pixel) {
  DecodedImage image{.width = width, .height = height, .pixels = {}};
  for (size_t i = 0; i < size_t{width} * height; ++i) {
    for (const int channel : pixel) image.pixels += static_cast<char>(channel);
  }
  return image;
}

Pixel PixelOf(const std::string& level, size_t index) {
  Pixel pixel;
  for (size_t i = 0; i < 4; ++i) {
    pixel[i] = static_cast<uint8_t>(level[index * 4 + i]);
  }
  return pixel;
}

constexpr Pixel kBlack = {0, 0, 0, 255};
constexpr Pixel kWhite = {255, 255, 255, 255};

TEST(BuildTextureTest, KeepsTheFullSizeUnchanged) {
  const DecodedImage image = MakeImage(2, 1, {{1, 2, 3, 4}, {250, 100, 9, 0}});
  for (const TextureUsage usage :
       {TextureUsage::kColor, TextureUsage::kData, TextureUsage::kNormal}) {
    const Texture texture = BuildTexture(image, {.usage = usage});
    EXPECT_EQ(texture.mips[0], image.pixels);
    EXPECT_EQ(texture.mips.size(), 2);
    EXPECT_EQ(texture.format, usage == TextureUsage::kColor
                                  ? TextureFormat::kRgba8Srgb
                                  : TextureFormat::kRgba8);
  }
  EXPECT_EQ(BuildTexture(image, {.mipmaps = false}).mips.size(), 1);
}

TEST(BuildTextureTest, AveragesColorsAsLight) {
  const DecodedImage image = MakeImage(2, 2, {kBlack, kWhite, kWhite, kBlack});
  // Half the light of white is 188 in sRGB, not 128.
  EXPECT_EQ(PixelOf(BuildTexture(image, {}).mips[1], 0),
            (Pixel{188, 188, 188, 255}));
  EXPECT_EQ(
      PixelOf(BuildTexture(image, {.usage = TextureUsage::kData}).mips[1], 0),
      (Pixel{128, 128, 128, 255}));
}

TEST(BuildTextureTest, IgnoresTheColorOfTransparentPixels) {
  const DecodedImage image =
      MakeImage(2, 1, {{200, 0, 0, 255}, {0, 255, 0, 0}});
  const Pixel mixed = PixelOf(BuildTexture(image, {}).mips[1], 0);
  EXPECT_NEAR(mixed[0], 200, 1);
  EXPECT_LT(mixed[1], 15);
  EXPECT_EQ(mixed[3], 128);
  // Numbers have no transparency.
  EXPECT_EQ(
      PixelOf(BuildTexture(image, {.usage = TextureUsage::kData}).mips[1], 0),
      (Pixel{100, 128, 0, 128}));
  // The color is kept if there is nothing else.
  const Texture invisible = BuildTexture(Uniform(4, 4, {10, 20, 30, 0}), {});
  EXPECT_EQ(PixelOf(invisible.mips[2], 0), (Pixel{10, 20, 30, 0}));
}

TEST(BuildTextureTest, KeepsTheLengthOfNormals) {
  // Tilted by 45 degrees to the left and to the right.
  const DecodedImage image =
      MakeImage(2, 1, {{37, 128, 218, 255}, {218, 128, 218, 255}});
  const TextureSettings settings{.usage = TextureUsage::kNormal};
  const Pixel mixed = PixelOf(BuildTexture(image, settings).mips[1], 0);
  EXPECT_NEAR(mixed[0], 128, 1);
  EXPECT_NEAR(mixed[1], 128, 1);
  EXPECT_EQ(mixed[2], 255);

  const DecodedImage opposite =
      MakeImage(2, 1, {{0, 0, 0, 255}, {255, 255, 255, 255}});
  EXPECT_EQ(PixelOf(BuildTexture(opposite, settings).mips[1], 0),
            (Pixel{128, 128, 255, 255}));
}

TEST(BuildTextureTest, WeighsEachPixelOfOddSizesEqually) {
  const TextureSettings settings{.usage = TextureUsage::kData};
  const DecodedImage image =
      MakeImage(3, 1, {{30, 0, 0, 255}, {60, 0, 0, 255}, {120, 0, 0, 255}});
  EXPECT_EQ(PixelOf(BuildTexture(image, settings).mips[1], 0)[0], 70);
  // A bright pixel must have the same effect wherever it is.
  for (size_t i = 0; i < 5; ++i) {
    DecodedImage row = Uniform(5, 1, kBlack);
    row.pixels[i * 4] = '\xFF';
    EXPECT_EQ(PixelOf(BuildTexture(row, settings).mips[2], 0)[0], 51) << i;
  }
}

TEST(BuildTextureTest, KeepsUniformImagesUniform) {
  for (const TextureUsage usage : {TextureUsage::kColor, TextureUsage::kData}) {
    const Pixel pixel = {13, 77, 201, 90};
    const Texture texture =
        BuildTexture(Uniform(37, 11, pixel), {.usage = usage, .max_size = 20});
    EXPECT_EQ(texture.width, 20);
    EXPECT_EQ(texture.height, 6);
    ASSERT_EQ(texture.mips.size(), 5);
    for (const std::string& level : texture.mips) {
      for (size_t i = 0; i < level.size() / 4; ++i) {
        ASSERT_EQ(PixelOf(level, i), pixel);
      }
    }
    EXPECT_TRUE(DecodeTexture(EncodeTexture(texture)).ok());
  }
}

TEST(BuildTextureTest, LimitsTheSize) {
  const Texture texture =
      BuildTexture(Uniform(300, 1, kWhite), {.max_size = 100});
  EXPECT_EQ(texture.width, 100);
  EXPECT_EQ(texture.height, 1);
  const Texture same = BuildTexture(Uniform(8, 4, kWhite), {.max_size = 8});
  EXPECT_EQ(same.width, 8);
}

}  // namespace
}  // namespace moengine
