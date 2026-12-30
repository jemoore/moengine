// Decoding of PNG and JPEG files.

#ifndef MOENGINE_EDITOR_IMAGE_H_
#define MOENGINE_EDITOR_IMAGE_H_

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "moengine/core/status.h"

namespace moengine {

struct DecodedImage {
  uint32_t width = 0;
  uint32_t height = 0;
  // Four bytes per pixel: red, green, blue, alpha. Row by row from the top.
  std::string pixels;
};

// Images with more pixels are refused.
inline constexpr uint64_t kMaxImagePixels = uint64_t{8192} * 8192;

// `file` may be damaged or malicious. Images with 16 bits per channel are
// reduced to 8. Color profiles and rotation in the metadata are ignored, as
// glTF requires.
StatusOr<DecodedImage> DecodeImage(std::string_view file);

// Returns a PNG file. `pixels` has four bytes for each pixel, as above, and
// must have the right size.
StatusOr<std::string> EncodePng(uint32_t width, uint32_t height,
                                std::span<const uint8_t> pixels);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_IMAGE_H_
