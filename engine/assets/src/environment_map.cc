#include "moengine/assets/environment_map.h"

#include <bit>
#include <cmath>

#include "moengine/assets/binary.h"
#include "moengine/assets/cooked_file.h"
#include "moengine/core/check.h"

namespace moengine {
namespace {

constexpr uint32_t kVersion = 1;
constexpr uint64_t kBytesPerPixel = 8;

uint64_t LevelBytes(uint32_t size, uint32_t level) {
  const uint64_t side = size >> level;
  return 6 * side * side * kBytesPerPixel;
}

bool AreValidSizes(uint32_t sky, uint32_t specular) {
  return std::has_single_bit(sky) && sky >= kMinCubeSize &&
         sky <= kMaxCubeSize && std::has_single_bit(specular) &&
         specular >= kMinCubeSize && specular <= kMaxSpecularSize;
}

void Write(const CubeMap& cube, uint32_t levels, BinaryWriter& writer) {
  MO_CHECK(cube.mips.size() == levels, "wrong number of levels");
  for (uint32_t i = 0; i < levels; ++i) {
    MO_CHECK(cube.mips[i].size() == LevelBytes(cube.size, i),
             "a level has the wrong size");
    writer.Bytes(cube.mips[i]);
  }
}

CubeMap Read(uint32_t size, uint32_t levels, BinaryReader& reader) {
  CubeMap cube{.size = size, .mips = {}};
  for (uint32_t i = 0; i < levels; ++i) {
    cube.mips.emplace_back(reader.Bytes(LevelBytes(size, i)));
  }
  return cube;
}

uint32_t AllLevels(uint32_t size) {
  return static_cast<uint32_t>(std::bit_width(size));
}

}  // namespace

Vec3 CubeDirection(uint32_t face, float s, float t) {
  const float u = s * 2 - 1;
  const float v = t * 2 - 1;
  switch (face) {
    case 0:
      return {1, -v, -u};
    case 1:
      return {-1, -v, u};
    case 2:
      return {u, 1, v};
    case 3:
      return {u, -1, -v};
    case 4:
      return {u, -v, 1};
    default:
      MO_CHECK(face == 5, "a cube has six faces");
      return {-u, -v, -1};
  }
}

Vec3 DiffuseLight(const std::array<Vec3, 9>& diffuse, const Vec3& normal) {
  const float x = normal.x;
  const float y = normal.y;
  const float z = normal.z;
  return diffuse[0] + diffuse[1] * y + diffuse[2] * z + diffuse[3] * x +
         diffuse[4] * (x * y) + diffuse[5] * (y * z) +
         diffuse[6] * (3 * z * z - 1) + diffuse[7] * (x * z) +
         diffuse[8] * (x * x - y * y);
}

std::string EncodeEnvironmentMap(const EnvironmentMap& map) {
  MO_CHECK(AreValidSizes(map.sky.size, map.specular.size), "invalid sizes");
  BinaryWriter writer;
  writer.U32(map.sky.size);
  writer.U32(map.specular.size);
  for (const Vec3& value : map.diffuse) {
    for (int i = 0; i < 3; ++i) writer.F32(value[i]);
  }
  Write(map.sky, AllLevels(map.sky.size), writer);
  Write(map.specular, kSpecularLevels, writer);
  return EncodeCookedFile(AssetType::kEnvironment, kVersion, writer.data());
}

StatusOr<EnvironmentMap> DecodeEnvironmentMap(std::string_view file) {
  MO_ASSIGN_OR_RETURN(
      const std::string_view payload,
      DecodeCookedFile(file, AssetType::kEnvironment, kVersion));
  BinaryReader reader(payload);
  const uint32_t sky_size = reader.U32();
  const uint32_t specular_size = reader.U32();
  EnvironmentMap map;
  for (Vec3& value : map.diffuse) {
    for (int i = 0; i < 3; ++i) {
      value[i] = reader.F32();
      if (!std::isfinite(value[i])) {
        return Status(StatusCode::kDataLoss, "invalid environment light");
      }
    }
  }
  MO_RETURN_IF_ERROR(reader.status());
  if (!AreValidSizes(sky_size, specular_size)) {
    return Status(StatusCode::kDataLoss, "invalid environment header");
  }
  map.sky = Read(sky_size, AllLevels(sky_size), reader);
  map.specular = Read(specular_size, kSpecularLevels, reader);
  MO_RETURN_IF_ERROR(reader.Finish());
  return map;
}

}  // namespace moengine
