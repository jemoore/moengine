// Cooked textures.

#ifndef MOENGINE_ASSETS_TEXTURE_H_
#define MOENGINE_ASSETS_TEXTURE_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/status.h"

namespace moengine {

// Written to files: never change or reuse a number.
enum class TextureFormat : uint32_t {
  kRgba8 = 1,      // Numbers, such as roughness or normals.
  kRgba8Srgb = 2,  // Colors. The GPU converts them to linear when reading.
};

inline constexpr uint32_t kMaxTextureSize = 16384;

struct Texture {
  TextureFormat format = TextureFormat::kRgba8Srgb;
  uint32_t width = 0;
  uint32_t height = 0;
  // Pixels of each level, row by row from the top, without gaps. The first one
  // has the full size, and each further one half of the one before. Either only
  // the first, or all down to 1x1.
  std::vector<std::string> mips;
};

// The width or height of a level.
constexpr uint32_t MipSize(uint32_t size, uint32_t level) {
  const uint32_t result = level < 32 ? size >> level : 0;
  return result > 0 ? result : 1;
}
// How many levels there are down to 1x1.
uint32_t FullMipCount(uint32_t width, uint32_t height);

// Returns a cooked file. `texture` must be valid as described above.
std::string EncodeTexture(const Texture& texture);

// `file` may be damaged. The result is always valid.
StatusOr<Texture> DecodeTexture(std::string_view file);

}  // namespace moengine

#endif  // MOENGINE_ASSETS_TEXTURE_H_
