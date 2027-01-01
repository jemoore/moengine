#include "moengine/editor/image.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "crc32.h"
#include "fuzz.h"
#include "image_files.h"

namespace moengine {
namespace {

using testing::HasSubstr;

std::string Noise(size_t size) {
  std::mt19937 random(5);
  std::string result;
  for (size_t i = 0; i < size; ++i) {
    result += static_cast<char>(random() % 256);
  }
  return result;
}

TEST(DecodeImageTest, ReadsPng) {
  const std::string rgba = Noise(size_t{7} * 5 * 4);
  auto image = DecodeImage(MakePng(7, 5, 4, rgba));
  ASSERT_EQ(image.status(), OkStatus());
  EXPECT_EQ(image->width, 7);
  EXPECT_EQ(image->height, 5);
  EXPECT_EQ(image->pixels, rgba);

  image = DecodeImage(MakePng(2, 1, 3, "abcdef"));
  ASSERT_EQ(image.status(), OkStatus());
  EXPECT_EQ(image->pixels,
            "abc\xFF"
            "def\xFF");
  image = DecodeImage(MakePng(2, 1, 1, "ab"));
  ASSERT_EQ(image.status(), OkStatus());
  EXPECT_EQ(image->pixels,
            "aaa\xFF"
            "bbb\xFF");
}

TEST(EncodePngTest, CanBeRead) {
  const std::string rgba = Noise(size_t{7} * 5 * 4);
  const auto file =
      EncodePng(7, 5, std::vector<uint8_t>(rgba.begin(), rgba.end()));
  ASSERT_EQ(file.status(), OkStatus());
  const auto image = DecodeImage(*file);
  ASSERT_EQ(image.status(), OkStatus());
  EXPECT_EQ(image->width, 7);
  EXPECT_EQ(image->height, 5);
  EXPECT_EQ(image->pixels, rgba);
  EXPECT_FALSE(EncodePng(0, 0, {}).ok());
}

TEST(DecodeImageTest, ReadsJpeg) {
  const auto image =
      DecodeImage(MakeJpeg(16, 8, 3, std::string(size_t{16} * 8 * 3, 'x')));
  ASSERT_EQ(image.status(), OkStatus());
  EXPECT_EQ(image->width, 16);
  EXPECT_EQ(image->height, 8);
  ASSERT_EQ(image->pixels.size(), 16 * 8 * 4);
  EXPECT_NEAR(image->pixels[0], 'x', 3);
  EXPECT_EQ(image->pixels[3], '\xFF');
}

TEST(DecodeImageTest, NoticesEveryDamagedByteOfAPng) {
  std::string file = MakePng(7, 5, 4, Noise(size_t{7} * 5 * 4));
  for (char& byte : file) {
    byte = static_cast<char>(byte ^ 0x10);
    EXPECT_FALSE(DecodeImage(file).ok());
    byte = static_cast<char>(byte ^ 0x10);
  }
}

TEST(DecodeImageTest, NoticesMissingParts) {
  const std::string pixels = Noise(size_t{20} * 20 * 3);
  for (const std::string& file :
       {MakePng(20, 20, 3, pixels), MakeJpeg(20, 20, 3, pixels)}) {
    ASSERT_EQ(DecodeImage(file).status(), OkStatus());
    for (size_t length = 0; length < file.size(); ++length) {
      EXPECT_FALSE(DecodeImage(file.substr(0, length)).ok()) << length;
    }
  }
}

TEST(DecodeImageTest, RefusesOtherFiles) {
  EXPECT_THAT(DecodeImage("").status().message(), HasSubstr("not a PNG"));
  EXPECT_THAT(DecodeImage("GIF89a").status().message(), HasSubstr("not a PNG"));
}

TEST(DecodeImageTest, RefusesHugeImages) {
  const std::string row(16385, 'x');
  EXPECT_EQ(DecodeImage(MakePng(16385, 1, 1, row)).status().code(),
            StatusCode::kResourceExhausted);
  EXPECT_EQ(DecodeImage(MakePng(16384, 1, 1, row)).status(), OkStatus());

  // Each side is allowed, but not both together. A JPEG has no checksum, so its
  // size can be changed: it follows 5 bytes after the start of the frame.
  std::string file = MakeJpeg(8, 8, 3, std::string(size_t{8} * 8 * 3, 'x'));
  const size_t frame = file.find("\xFF\xC0");
  ASSERT_NE(frame, std::string::npos);
  for (const size_t offset : {size_t{5}, size_t{7}}) {
    file[frame + offset] = 0x30;
  }
  EXPECT_EQ(DecodeImage(file).status().code(), StatusCode::kResourceExhausted);
}

TEST(DecodeImageTest, SurvivesDamagedJpegs) {
  const int iterations = FuzzIterations(5'000);
  std::mt19937 random(FuzzSeed(1));
  const std::string original = MakeJpeg(24, 17, 3, Noise(size_t{24} * 17 * 3));
  for (int i = 0; i < iterations; ++i) {
    std::string file = original;
    for (size_t k = random() % 4 + 1; k > 0; --k) {
      file[random() % file.size()] = static_cast<char>(random() % 256);
    }
    const auto image = DecodeImage(file);
    if (image.ok()) {
      ASSERT_EQ(image->pixels.size(), size_t{image->width} * image->height * 4);
    }
  }
}

// PNG files have checksums, which are made right again, or nothing behind them
// would be tested.
TEST(DecodeImageTest, SurvivesWrongPngs) {
  const int iterations = FuzzIterations(5'000);
  std::mt19937 random(FuzzSeed(2));
  const std::string original = MakePng(24, 17, 4, Noise(size_t{24} * 17 * 4));
  const auto number = [](const std::string& file, size_t at) {
    size_t value = 0;
    for (size_t i = 0; i < 4; ++i) {
      value = value << 8 | static_cast<uint8_t>(file[at + i]);
    }
    return value;
  };
  int accepted = 0;
  for (int i = 0; i < iterations; ++i) {
    std::string file = original;
    // Each chunk has a length, a type, data and a checksum of type and data.
    for (size_t chunk = 8; chunk < file.size();) {
      const size_t length = number(file, chunk);
      const size_t data = chunk + 8;
      // Mostly the start, where the sizes and the codes are described.
      for (size_t k = random() % 3; k > 0 && length > 0; --k) {
        const size_t range = std::min<size_t>(length, 100);
        file[data + random() % range] = static_cast<char>(random() % 256);
      }
      const uint32_t crc =
          Crc32(std::string_view(file).substr(chunk + 4, length + 4));
      for (size_t k = 0; k < 4; ++k) {
        file[data + length + k] = static_cast<char>(crc >> (24 - 8 * k));
      }
      chunk = data + length + 4;
    }
    const auto image = DecodeImage(file);
    if (!image.ok()) continue;
    ++accepted;
    ASSERT_EQ(image->pixels.size(), size_t{image->width} * image->height * 4);
  }
  EXPECT_GT(accepted, 0);
  EXPECT_LT(accepted, iterations);
}

}  // namespace
}  // namespace moengine
