// Decoding of Radiance files (.hdr), the format of most HDRIs.

#ifndef MOENGINE_EDITOR_HDR_IMAGE_H_
#define MOENGINE_EDITOR_HDR_IMAGE_H_

#include <cstdint>
#include <string_view>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/core/status.h"

namespace moengine {

struct HdrImage {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<Vec3> pixels;  // Linear colors, row by row from the top.
};

// `file` may be damaged or malicious. Ignores the exposure in the header, like
// most programs. Unlike stb_image, never replaces missing data by black.
StatusOr<HdrImage> DecodeHdrImage(std::string_view file);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_HDR_IMAGE_H_
