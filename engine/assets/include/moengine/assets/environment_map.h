// Cooked environment maps: light from all directions, prepared for shading. See
// docs/design/02-renderer.md, section 6.

#ifndef MOENGINE_ASSETS_ENVIRONMENT_MAP_H_
#define MOENGINE_ASSETS_ENVIRONMENT_MAP_H_

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/core/status.h"

namespace moengine {

// Per side of a face. All sizes are powers of two.
inline constexpr uint32_t kMinCubeSize = 32;
inline constexpr uint32_t kMaxCubeSize = 2048;
inline constexpr uint32_t kMaxSpecularSize = 256;
inline constexpr uint32_t kSpecularLevels = 6;

// The direction of a point on a face, not normalized. `s` goes right and `t`
// down, both from 0 to 1. The faces are +X, -X, +Y, -Y, +Z and -Z, as in
// Vulkan.
Vec3 CubeDirection(uint32_t face, float s, float t);

struct CubeMap {
  uint32_t size = 0;
  // Each level has half the size of the one before, and holds the pixels of all
  // six faces, row by row from the top: red, green, blue and an unused 1 as
  // 16-bit floating-point numbers.
  std::vector<std::string> mips;
};

struct EnvironmentMap {
  // What is seen directly, with all levels down to 1x1.
  CubeMap sky;
  // What surfaces reflect, with kSpecularLevels levels. Level i is for the
  // roughness i / (kSpecularLevels - 1).
  CubeMap specular;
  // For DiffuseLight.
  std::array<Vec3, 9> diffuse = {};
};

// What a white matte surface with this normal reflects, or less than 0 where
// the approximation fails, which callers should replace by 0. Shaders use the
// same formula.
Vec3 DiffuseLight(const std::array<Vec3, 9>& diffuse, const Vec3& normal);

// Returns a cooked file. `map` must be valid as described above.
std::string EncodeEnvironmentMap(const EnvironmentMap& map);

// `file` may be damaged. The result always has valid sizes.
StatusOr<EnvironmentMap> DecodeEnvironmentMap(std::string_view file);

}  // namespace moengine

#endif  // MOENGINE_ASSETS_ENVIRONMENT_MAP_H_
