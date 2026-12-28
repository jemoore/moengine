#include "image.h"

#include <gtest/gtest.h>

namespace moengine {
namespace {

// Gray, with a white square.
Image Square(int x, int y, int size, uint8_t gray = 100) {
  Image image{.width = 64, .height = 48, .pixels = {}};
  for (int v = 0; v < image.height; ++v) {
    for (int u = 0; u < image.width; ++u) {
      const bool inside = u >= x && u < x + size && v >= y && v < y + size;
      const uint8_t value = inside ? 255 : gray;
      image.pixels.push_back({value, value, value, 255});
    }
  }
  return image;
}

TEST(CompareImagesTest, IgnoresRoundingAndSmallShifts) {
  const Image image = Square(10, 10, 20);
  EXPECT_EQ(CompareImages(image, image).fraction, 0);
  EXPECT_EQ(CompareImages(image, Square(11, 9, 20)).fraction, 0);
  EXPECT_EQ(CompareImages(image, Square(10, 10, 20, 108)).fraction, 0);
}

TEST(CompareImagesTest, IgnoresHowAnEdgeIsBlended) {
  // A dark and a bright half, with one column between them.
  const auto edge = [](uint8_t blend) {
    Image image{.width = 9, .height = 4, .pixels = {}};
    for (int y = 0; y < image.height; ++y) {
      for (int x = 0; x < image.width; ++x) {
        const uint8_t value = x < 4 ? 50 : x > 4 ? 200 : blend;
        image.pixels.push_back({value, value, value, 255});
      }
    }
    return image;
  };
  EXPECT_EQ(CompareImages(edge(110), edge(126)).fraction, 0);
  EXPECT_GT(CompareImages(edge(110), edge(127)).fraction, 0.1);
  // Not a blend of the two sides.
  EXPECT_GT(CompareImages(edge(190), edge(209)).fraction, 0.1);
  EXPECT_GT(CompareImages(edge(60), edge(41)).fraction, 0.1);
}

TEST(CompareImagesTest, FindsVisibleChanges) {
  const Image image = Square(10, 10, 20);
  EXPECT_GT(CompareImages(image, Square(13, 10, 20)).fraction, 0.01);
  EXPECT_GT(CompareImages(image, Square(10, 10, 20, 109)).fraction, 0.8);
}

TEST(CompareImagesTest, FindsDetailsPresentInOneImageOnly) {
  const Image with_dot = Square(30, 30, 1);
  const Image without = Square(0, 0, 0);
  const double pixel = 1.0 / (64 * 48);
  EXPECT_DOUBLE_EQ(CompareImages(with_dot, without).fraction, pixel);
  EXPECT_DOUBLE_EQ(CompareImages(without, with_dot).fraction, pixel);
  EXPECT_EQ(CompareImages(without, with_dot).map.at(30, 30)[0], 255);
  EXPECT_EQ(CompareImages(without, with_dot).map.at(31, 30)[0], 0);
}

TEST(PngTest, RoundTrips) {
  const std::filesystem::path path =
      std::filesystem::path(MOENGINE_GOLDEN_FAILURE_DIRECTORY) /
      "round_trip.png";
  const Image image = Square(3, 4, 5);
  ASSERT_EQ(WritePng(image, path), OkStatus());
  const StatusOr<Image> read = ReadPng(path);
  std::filesystem::remove(path);
  ASSERT_TRUE(read.ok()) << read.status();
  EXPECT_EQ(read->width, image.width);
  EXPECT_EQ(read->height, image.height);
  EXPECT_EQ(read->pixels, image.pixels);
  EXPECT_FALSE(ReadPng(path).ok());
}

}  // namespace
}  // namespace moengine
