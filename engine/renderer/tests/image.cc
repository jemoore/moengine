#include "image.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <system_error>

#include "moengine/core/check.h"
#include "moengine/core/file_system.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#include <stb_image_write.h>

namespace moengine {
namespace {

// Whether `pixel` could be what another GPU draws where `image` has (x, y):
// close to a pixel there or next to it, or a different blend of the same edge.
bool IsPlausible(const Image& image, int x, int y, const Image::Pixel& pixel,
                 int tolerance) {
  Image::Pixel low = image.at(x, y);
  Image::Pixel high = low;
  int smallest_difference = 255;
  for (int v = std::max(0, y - 1); v <= std::min(image.height - 1, y + 1);
       ++v) {
    for (int u = std::max(0, x - 1); u <= std::min(image.width - 1, x + 1);
         ++u) {
      const Image::Pixel& nearby = image.at(u, v);
      int difference = 0;
      for (size_t i = 0; i < pixel.size(); ++i) {
        difference = std::max(difference, std::abs(pixel[i] - nearby[i]));
        low[i] = std::min(low[i], nearby[i]);
        high[i] = std::max(high[i], nearby[i]);
      }
      smallest_difference = std::min(smallest_difference, difference);
    }
  }
  if (smallest_difference <= tolerance) return true;
  if (smallest_difference > 2 * tolerance) return false;
  for (size_t i = 0; i < pixel.size(); ++i) {
    if (pixel[i] < low[i] || pixel[i] > high[i]) return false;
  }
  return true;
}

}  // namespace

StatusOr<Image> ReadPng(const std::filesystem::path& path) {
  MO_ASSIGN_OR_RETURN(const FileSystem files,
                      FileSystem::Open(path.parent_path()));
  MO_ASSIGN_OR_RETURN(const std::string bytes,
                      files.ReadFile(path.filename().string()));
  Image image;
  const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> data(
      stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()),
                            static_cast<int>(bytes.size()), &image.width,
                            &image.height, nullptr, 4),
      &stbi_image_free);
  if (!data) {
    return Status(StatusCode::kDataLoss,
                  path.string() + ": " + stbi_failure_reason());
  }
  const auto* const pixels = reinterpret_cast<const Image::Pixel*>(data.get());
  image.pixels.assign(pixels, pixels + image.width * image.height);
  return image;
}

Status WritePng(const Image& image, const std::filesystem::path& path) {
  std::string bytes;
  const auto append = [](void* context, void* data, int size) {
    static_cast<std::string*>(context)->append(static_cast<const char*>(data),
                                               static_cast<size_t>(size));
  };
  if (!stbi_write_png_to_func(append, &bytes, image.width, image.height, 4,
                              image.pixels.data(), image.width * 4)) {
    return Status(StatusCode::kInternal, "cannot encode a PNG");
  }
  std::error_code error;
  std::filesystem::create_directories(path.parent_path(), error);
  MO_ASSIGN_OR_RETURN(const FileSystem files,
                      FileSystem::Open(path.parent_path()));
  return files.WriteFile(path.filename().string(), bytes);
}

ImageDifference CompareImages(const Image& a, const Image& b, int tolerance) {
  MO_CHECK(a.width == b.width && a.height == b.height,
           "images must have the same size");
  ImageDifference result;
  result.map = {.width = a.width, .height = a.height, .pixels = {}};
  result.map.pixels.reserve(a.pixels.size());
  size_t count = 0;
  for (int y = 0; y < a.height; ++y) {
    for (int x = 0; x < a.width; ++x) {
      // Both ways: something that only one image has is found only from there.
      const bool same = IsPlausible(b, x, y, a.at(x, y), tolerance) &&
                        IsPlausible(a, x, y, b.at(x, y), tolerance);
      count += same ? 0 : 1;
      const uint8_t value = same ? 0 : 255;
      result.map.pixels.push_back({value, value, value, 255});
    }
  }
  if (!a.pixels.empty()) {
    result.fraction =
        static_cast<double>(count) / static_cast<double>(a.pixels.size());
  }
  return result;
}

void ExpectMatchesGolden(const Image& image, const char* name) {
  const std::string file = std::string(name) + ".png";
  const std::filesystem::path golden_path =
      std::filesystem::path(MOENGINE_GOLDEN_DIRECTORY) / file;
  if (std::getenv("MOENGINE_UPDATE_GOLDENS")) {
    ASSERT_EQ(WritePng(image, golden_path), OkStatus());
    std::cout << "Updated " << golden_path << "\n";
    return;
  }
  const std::filesystem::path failures = MOENGINE_GOLDEN_FAILURE_DIRECTORY;
  const StatusOr<Image> golden = ReadPng(golden_path);
  if (!golden.ok() || golden->width != image.width ||
      golden->height != image.height) {
    EXPECT_EQ(WritePng(image, failures / file), OkStatus());
    FAIL() << "no golden image of this size: " << golden.status();
  }
  constexpr double kMaxFraction = 0.001;
  const ImageDifference difference = CompareImages(image, *golden);
  std::cout << "Differs from golden in " << difference.fraction * 100
            << "% of pixels\n";
  if (difference.fraction <= kMaxFraction) return;
  EXPECT_EQ(WritePng(image, failures / file), OkStatus());
  EXPECT_EQ(WritePng(difference.map,
                     failures / (std::string(name) + ".difference.png")),
            OkStatus());
  FAIL() << name << " differs from its golden image; see " << failures;
}

}  // namespace moengine
