#include "moengine/editor/hdr_image.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <random>
#include <string>
#include <string_view>

#include "fuzz.h"

namespace moengine {
namespace {

using testing::HasSubstr;

constexpr std::string_view kHeaderText =
    "#?RADIANCE\n# comment\nFORMAT=32-bit_rle_rgbe\nEXPOSURE=2\n\n";

std::string Header() { return std::string(kHeaderText); }

std::string Bytes(std::initializer_list<int> values) {
  std::string result;
  for (const int value : values) result += static_cast<char>(value);
  return result;
}

// Two rows of eight pixels. The first has runs, and the second does not.
std::string Compressed() {
  return Header() + "-Y 2 +X 8\n" +
         Bytes({2, 2, 0, 8,              //
                128 + 8, 128,            //
                3, 1, 2, 3, 128 + 5, 9,  //
                128 + 7, 0, 1, 64,       //
                128 + 8, 129}) +
         Bytes({2, 2, 0, 8}) + Bytes({128 + 8, 10}) + Bytes({128 + 8, 20}) +
         Bytes({128 + 8, 30}) + Bytes({8, 0, 128, 136, 137, 1, 255, 136, 136});
}

std::string ErrorOf(const std::string& file) {
  return DecodeHdrImage(file).status().ToString();
}

TEST(DecodeHdrImageTest, ReadsCompressedRows) {
  const auto image = DecodeHdrImage(Compressed());
  ASSERT_EQ(image.status(), OkStatus());
  EXPECT_EQ(image->width, 8);
  EXPECT_EQ(image->height, 2);
  ASSERT_EQ(image->pixels.size(), 16);
  // An exponent of 128 stands for 1/256, so 129 is twice that.
  EXPECT_EQ(image->pixels[0], Vec3(1, 1.0f / 128, 0));
  EXPECT_EQ(image->pixels[2], Vec3(1, 3.0f / 128, 0));
  EXPECT_EQ(image->pixels[7], Vec3(1, 9.0f / 128, 0.5f));
  EXPECT_EQ(image->pixels[8], Vec3(0));
  EXPECT_EQ(image->pixels[10], Vec3(10, 20, 30));
  EXPECT_EQ(image->pixels[11], Vec3(20, 40, 60));
}

TEST(DecodeHdrImageTest, ReadsPlainRows) {
  const auto image = DecodeHdrImage(Header() + "-Y 1 +X 2\n" +
                                    Bytes({128, 64, 0, 129, 1, 2, 3, 136}));
  ASSERT_EQ(image.status(), OkStatus());
  EXPECT_EQ(image->pixels[0], Vec3(1, 0.5f, 0));
  EXPECT_EQ(image->pixels[1], Vec3(1, 2, 3));
}

TEST(DecodeHdrImageTest, ExplainsErrors) {
  EXPECT_THAT(ErrorOf(""), HasSubstr("not a Radiance image"));
  EXPECT_THAT(ErrorOf("#?RADIANCE\n\n-Y 1 +X 1\nabcd"), HasSubstr("no format"));
  EXPECT_THAT(ErrorOf("#?RADIANCE\nFORMAT=32-bit_rle_xyze\n\n"),
              HasSubstr("RGB"));
  EXPECT_THAT(ErrorOf(Header() + "+Y 1 +X 1\nabcd"), HasSubstr("top left"));
  EXPECT_THAT(ErrorOf(Header() + "-Y 1 +X 1 \nabcd"), HasSubstr("top left"));
  EXPECT_THAT(ErrorOf(Header() + "-Y 0 +X 1\nabcd"), HasSubstr("no pixels"));
  EXPECT_THAT(ErrorOf(Header() + "-Y 16384 +X 16384\nabcd"),
              HasSubstr("too large"));
  EXPECT_THAT(ErrorOf(Header() + "-Y 4000 +X 8000\nabcd"),
              HasSubstr("too early"));
  EXPECT_THAT(ErrorOf(Header() + "-Y 1 +X 8\n" + Bytes({2, 2, 0, 9})),
              HasSubstr("wrong width"));
  EXPECT_THAT(ErrorOf(Header() + "-Y 1 +X 8\n" + Bytes({2, 2, 0, 8, 137, 0})),
              HasSubstr("too long"));
  EXPECT_THAT(ErrorOf(Header() + "-Y 1 +X 8\n" + Bytes({2, 2, 0, 8, 0, 0})),
              HasSubstr("too long"));
  EXPECT_THAT(ErrorOf(Header() + "-Y 1 +X 1\n" + Bytes({1, 1, 1, 5})),
              HasSubstr("compression"));
}

TEST(DecodeHdrImageTest, NoticesMissingData) {
  const std::string file = Compressed();
  for (size_t size = 0; size < file.size(); ++size) {
    EXPECT_FALSE(DecodeHdrImage(file.substr(0, size)).ok()) << size;
  }
}

TEST(DecodeHdrImageTest, SurvivesDamage) {
  const std::string original = Compressed();
  const int iterations = FuzzIterations(20'000);
  std::mt19937 random(FuzzSeed(5));
  for (int i = 0; i < iterations; ++i) {
    std::string file = original;
    for (size_t k = random() % 3 + 1; k > 0; --k) {
      file[random() % file.size()] = static_cast<char>(random() % 256);
    }
    const auto image = DecodeHdrImage(file);
    if (image.ok()) {
      ASSERT_EQ(image->pixels.size(), size_t{image->width} * image->height);
    }
  }
}

}  // namespace
}  // namespace moengine
