// Turns panoramas into environment maps.

#ifndef MOENGINE_EDITOR_ENVIRONMENT_BUILDER_H_
#define MOENGINE_EDITOR_ENVIRONMENT_BUILDER_H_

#include <cstdint>

#include "moengine/assets/environment_map.h"
#include "moengine/editor/hdr_image.h"

namespace moengine {

// Samples per pixel for the first blurred level of the reflections. The next
// three levels take four times as many each, since rough surfaces reflect more
// of the sky, and the levels have a fourth of the pixels.
inline constexpr uint32_t kSpecularSamples = 1024;

struct BuiltEnvironment {
  EnvironmentMap map;
  // Whether a large part of the light comes from a tiny area.
  bool has_sun = false;
};

// `image` must be twice as wide as high and show all directions: the middle is
// -Z (forward), right of it is +X, and the top row is +Y. The sky gets at most
// `max_size` pixels per side, which must be a valid size of a cube map, and
// fewer if the image has less detail.
//
// Runs on the CPU, so that importing needs no GPU and always gives the same
// result.
BuiltEnvironment BuildEnvironment(const HdrImage& image, uint32_t max_size,
                                  uint32_t specular_samples = kSpecularSamples);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_ENVIRONMENT_BUILDER_H_
