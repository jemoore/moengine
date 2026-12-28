// Turns decoded images into textures with mips.

#ifndef MOENGINE_EDITOR_TEXTURE_BUILDER_H_
#define MOENGINE_EDITOR_TEXTURE_BUILDER_H_

#include "moengine/assets/texture.h"
#include "moengine/editor/image.h"

namespace moengine {

enum class TextureUsage {
  kColor,   // sRGB colors with linear alpha.
  kData,    // Independent numbers, such as roughness.
  kNormal,  // Directions, with 0 to 255 meaning -1 to 1.
};

struct TextureSettings {
  TextureUsage usage = TextureUsage::kColor;
  // Larger images are scaled down, keeping their proportions.
  int max_size = 4096;
  bool mipmaps = true;
};

// `image` must not be empty, and `max_size` must be from 1 to kMaxTextureSize.
//
// Each pixel of a smaller level is the average of the area it covers. Colors
// are averaged as light, not as sRGB numbers, which would make distant surfaces
// too dark, and transparent pixels hardly count, or their invisible color would
// show at edges. Normals keep the length 1.
Texture BuildTexture(const DecodedImage& image,
                     const TextureSettings& settings);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_TEXTURE_BUILDER_H_
