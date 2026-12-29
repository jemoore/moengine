#include "moengine/assets/environment_map.h"

#include <gtest/gtest.h>

#include <limits>
#include <string>

#include "moengine/assets/binary.h"
#include "moengine/assets/cooked_file.h"

namespace moengine {
namespace {

CubeMap MakeCube(uint32_t size, uint32_t levels, char first) {
  CubeMap cube{.size = size, .mips = {}};
  for (uint32_t i = 0; i < levels; ++i) {
    const size_t side = size >> i;
    cube.mips.emplace_back(side * side * 6 * 8,
                           static_cast<char>(first + static_cast<char>(i)));
  }
  return cube;
}

std::string Payload(uint32_t sky, uint32_t specular, float light, size_t rest) {
  BinaryWriter writer;
  writer.U32(sky);
  writer.U32(specular);
  for (int i = 0; i < 27; ++i) writer.F32(light);
  writer.Bytes(std::string(rest, 'x'));
  return EncodeCookedFile(AssetType::kEnvironment, 1, writer.data());
}

TEST(EnvironmentMapTest, SurvivesSaving) {
  EnvironmentMap map{.sky = MakeCube(64, 7, 'a'),
                     .specular = MakeCube(32, 6, 'A')};
  for (size_t i = 0; i < 9; ++i) {
    map.diffuse[i] = Vec3(static_cast<float>(i), -1, 0.5f);
  }
  const std::string file = EncodeEnvironmentMap(map);
  const auto decoded = DecodeEnvironmentMap(file);
  ASSERT_EQ(decoded.status(), OkStatus());
  EXPECT_EQ(decoded->sky.size, 64);
  EXPECT_EQ(decoded->sky.mips, map.sky.mips);
  EXPECT_EQ(decoded->specular.size, 32);
  EXPECT_EQ(decoded->specular.mips, map.specular.mips);
  EXPECT_EQ(decoded->diffuse, map.diffuse);
}

TEST(EnvironmentMapTest, RefusesInvalidFiles) {
  const auto code = [](const std::string& file) {
    return DecodeEnvironmentMap(file).status().code();
  };
  // Six faces of 8 bytes per pixel, for all levels of both.
  constexpr size_t kRest = size_t{6} * 8 * (2 * (1024 + 256 + 64 + 16 + 4 + 1));
  EXPECT_EQ(code(Payload(32, 32, 1, kRest)), StatusCode::kOk);
  EXPECT_EQ(code(Payload(32, 32, 1, kRest - 1)), StatusCode::kDataLoss);
  EXPECT_EQ(code(Payload(32, 32, 1, kRest + 1)), StatusCode::kDataLoss);
  for (const uint32_t size : {0u, 16u, 33u, 4096u, 0x80000000u}) {
    EXPECT_EQ(code(Payload(size, 32, 1, kRest)), StatusCode::kDataLoss);
    EXPECT_EQ(code(Payload(32, size, 1, kRest)), StatusCode::kDataLoss);
  }
  EXPECT_EQ(
      code(Payload(32, 32, std::numeric_limits<float>::infinity(), kRest)),
      StatusCode::kDataLoss);
  EXPECT_EQ(code(""), StatusCode::kDataLoss);
}

TEST(CubeDirectionTest, FollowsVulkan) {
  // From the table of cube map faces in the Vulkan specification.
  EXPECT_EQ(CubeDirection(0, 0.5f, 0.5f), Vec3(1, 0, 0));
  EXPECT_EQ(CubeDirection(0, 1, 0), Vec3(1, 1, -1));
  EXPECT_EQ(CubeDirection(1, 1, 0), Vec3(-1, 1, 1));
  EXPECT_EQ(CubeDirection(2, 1, 0), Vec3(1, 1, -1));
  EXPECT_EQ(CubeDirection(3, 1, 0), Vec3(1, -1, 1));
  EXPECT_EQ(CubeDirection(4, 1, 0), Vec3(1, 1, 1));
  EXPECT_EQ(CubeDirection(5, 1, 0), Vec3(-1, 1, -1));
}

}  // namespace
}  // namespace moengine
