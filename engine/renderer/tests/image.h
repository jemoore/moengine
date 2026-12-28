// Images in memory and on disk, and comparing them.

#ifndef MOENGINE_RENDERER_TESTS_IMAGE_H_
#define MOENGINE_RENDERER_TESTS_IMAGE_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

#include "moengine/core/status.h"

namespace moengine {

struct Image {
  using Pixel = std::array<uint8_t, 4>;  // RGBA

  int width = 0;
  int height = 0;
  std::vector<Pixel> pixels;  // Rows from top to bottom.

  const Pixel& at(int x, int y) const {
    return pixels[static_cast<size_t>(y) * static_cast<size_t>(width) +
                  static_cast<size_t>(x)];
  }
};

StatusOr<Image> ReadPng(const std::filesystem::path& path);
Status WritePng(const Image& image, const std::filesystem::path& path);

struct ImageDifference {
  // Share of pixels, 0 to 1, that differ visibly.
  double fraction = 0;
  // White where they do.
  Image map;
};

// Compares images of the same size. GPUs round differently and place edges a
// little differently, so a pixel is the same if one around it in the other
// image is within `tolerance` in every channel. They also blend the colors at
// an edge in different proportions, so twice that is allowed for a pixel whose
// channels are all within the range of those around it. Allowing more would
// hide wrong texture filtering.
ImageDifference CompareImages(const Image& a, const Image& b,
                              int tolerance = 8);

// Fails the current test if `image` differs from tests/golden/<name>.png in
// more than one of 1000 pixels. The actual image and a map of the differences
// are then written to the build directory. With MOENGINE_UPDATE_GOLDENS set,
// writes the golden image instead.
void ExpectMatchesGolden(const Image& image, const char* name);

}  // namespace moengine

#endif  // MOENGINE_RENDERER_TESTS_IMAGE_H_
