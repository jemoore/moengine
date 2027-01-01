// Gives decoders files that are wrong on purpose: their checksums are right.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <random>
#include <string>
#include <string_view>

#include "fuzz.h"
#include "moengine/assets/binary.h"
#include "moengine/assets/content_hash.h"
#include "moengine/assets/cooked_file.h"
#include "moengine/assets/environment_map.h"
#include "moengine/assets/material.h"
#include "moengine/assets/mesh.h"
#include "moengine/assets/package.h"
#include "moengine/assets/texture.h"
#include "temp_dir.h"

namespace moengine {
namespace {

class DecoderFuzzTest : public testing::Test {
 protected:
  size_t Below(size_t limit) { return random_() % limit; }

  // Most changes are to numbers, of which the first ones say how much follows.
  std::string Damage(std::string bytes) {
    for (size_t i = Below(3) + 1; i > 0 && !bytes.empty(); --i) {
      const size_t range =
          Below(3) == 0 ? bytes.size() : std::min<size_t>(bytes.size(), 48);
      const size_t at = Below(range);
      switch (Below(8)) {
        case 0:
          bytes.resize(at);
          break;
        case 1:
          bytes.insert(at, bytes.substr(Below(bytes.size()), Below(70)));
          break;
        case 2:
          bytes.erase(at, Below(70) + 1);
          break;
        default: {
          constexpr std::array<uint64_t, 10> kNumbers = {
              0,          1,          2,          0x7f,       0xff,
              0x7fffffff, 0x80000000, 0xffffffff, 1ULL << 62, ~0ULL};
          const uint64_t number =
              Below(4) == 0 ? random_() : kNumbers.at(Below(kNumbers.size()));
          const size_t size = size_t{1} << Below(4);
          // Where a number is likely to begin.
          const size_t begin = at / 4 * 4;
          for (size_t k = 0; k < size && begin + k < bytes.size(); ++k) {
            bytes[begin + k] = static_cast<char>(number >> (8 * k));
          }
        }
      }
    }
    return bytes;
  }

  // `decode` returns whether it accepted the file, after checking the result.
  void Check(AssetType type, const std::string& file,
             const std::function<bool(const std::string&)>& decode,
             int share = 1) {
    constexpr uint32_t kVersion = 1;
    const auto payload = DecodeCookedFile(file, type, kVersion);
    ASSERT_EQ(payload.status(), OkStatus());
    ASSERT_TRUE(decode(file));
    int accepted = 0;
    const int iterations = FuzzIterations(20'000) / share;
    for (int i = 0; i < iterations && !HasFailure(); ++i) {
      const std::string damaged = Damage(std::string(*payload));
      if (decode(EncodeCookedFile(type, kVersion, damaged))) ++accepted;
    }
    std::cout << accepted << " of " << iterations << " were accepted\n";
    EXPECT_GT(accepted, 0);
    EXPECT_LT(accepted, iterations);
  }

  std::mt19937_64 random_{FuzzSeed(3)};
};

TEST_F(DecoderFuzzTest, Meshes) {
  Mesh mesh;
  mesh.vertices.resize(5);
  mesh.indices = {0, 1, 2, 2, 3, 4};
  mesh.submeshes = {{.first_index = 0, .index_count = 3},
                    {.first_index = 3, .index_count = 3, .material_slot = 1}};
  Check(AssetType::kMesh, EncodeMesh(mesh), [](const std::string& file) {
    const StatusOr<Mesh> result = DecodeMesh(file);
    if (!result.ok()) return false;
    for (const uint32_t index : result->indices) {
      EXPECT_LT(index, result->vertices.size());
    }
    // It checks everything that the renderer relies on.
    EncodeMesh(*result);
    return true;
  });
}

TEST_F(DecoderFuzzTest, Textures) {
  Texture texture{.format = TextureFormat::kRgba8, .width = 4, .height = 2};
  texture.mips = {std::string(32, 'a'), std::string(8, 'b'),
                  std::string(4, 'c')};
  Check(AssetType::kTexture, EncodeTexture(texture),
        [](const std::string& file) {
          const StatusOr<Texture> result = DecodeTexture(file);
          if (!result.ok()) return false;
          EncodeTexture(*result);
          return true;
        });
}

TEST_F(DecoderFuzzTest, Environments) {
  const auto cube = [](uint32_t size, uint32_t levels) {
    CubeMap map{.size = size, .mips = {}};
    for (uint32_t i = 0; i < levels; ++i) {
      const size_t side = size >> i;
      map.mips.emplace_back(6 * side * side * 8, 'x');
    }
    return map;
  };
  EnvironmentMap map;
  map.sky = cube(kMinCubeSize,
                 static_cast<uint32_t>(std::bit_width(uint32_t{kMinCubeSize})));
  map.specular = cube(kMinCubeSize, kSpecularLevels);
  Check(
      AssetType::kEnvironment, EncodeEnvironmentMap(map),
      [](const std::string& file) {
        const StatusOr<EnvironmentMap> result = DecodeEnvironmentMap(file);
        if (!result.ok()) return false;
        EncodeEnvironmentMap(*result);
        return true;
      },
      /*share=*/10);
}

TEST_F(DecoderFuzzTest, Materials) {
  TypeRegistry types;
  RegisterMaterialTypes(types);
  Material material;
  material.base_color_texture.texture = {.id = AssetId::Random(), .path = "a"};
  material.emissive = Vec3(1, 0.5f, 0);
  material.roughness = 0.25f;
  material.alpha_mode = AlphaMode::kMask;
  Check(AssetType::kMaterial, *EncodeMaterial(types, material),
        [&](const std::string& file) {
          const StatusOr<Material> result = DecodeMaterial(types, file);
          if (!result.ok()) return false;
          EXPECT_EQ(EncodeMaterial(types, *result).status(), OkStatus());
          return true;
        });
}

TEST_F(DecoderFuzzTest, Packages) {
  constexpr size_t kListOffsetAt = 8 + 4;
  constexpr size_t kHashAt = kListOffsetAt + 8 + 8;
  constexpr size_t kHeaderBytes = kHashAt + 16;
  const TempDir directory;
  const std::filesystem::path path = directory.path() / "a.mopak";
  {
    const auto writer = PackageWriter::Create(path);
    ASSERT_EQ(writer.status(), OkStatus());
    ASSERT_EQ((*writer)->Add("a", "short"), OkStatus());
    ASSERT_EQ((*writer)->Add("b/c", std::string(5000, 'z')), OkStatus());
    ASSERT_EQ((*writer)->Finish(), OkStatus());
  }
  std::string original;
  {
    std::ifstream stream(path, std::ios::binary);
    original.assign(std::istreambuf_iterator<char>(stream), {});
  }
  BinaryReader numbers(std::string_view(original).substr(kListOffsetAt));
  const uint64_t offset = numbers.U64();
  const int iterations = FuzzIterations(20'000) / 10;
  int opened = 0;
  int read = 0;
  for (int i = 0; i < iterations; ++i) {
    const std::string list = Damage(original.substr(offset));
    // Also what is stored, for the decompression.
    std::string content = original.substr(kHeaderBytes, offset - kHeaderBytes);
    const bool has_same_content = i % 2 == 0;
    if (!has_same_content) content = Damage(content);
    content.resize(offset - kHeaderBytes);

    BinaryWriter header;
    header.Bytes(std::string_view(original).substr(0, kListOffsetAt));
    header.U64(offset);
    header.U64(list.size());
    const ContentHash hash =
        ContentHasher().Add(uint64_t{1}).Add(offset).Add(list).Finish();
    for (const uint8_t byte : hash.bytes) header.U8(byte);
    std::ofstream(path, std::ios::binary | std::ios::trunc)
        << header.data() << content << list;

    const auto package = Package::Open(path);
    if (!package.ok()) continue;
    ++opened;
    for (const auto& [name, file] : (*package)->files()) {
      // A file that claims to be huge is allowed, but not worth the time.
      if (file.size > 1'000'000) continue;
      const StatusOr<std::string> text = (*package)->Read(name);
      if (!text.ok()) continue;
      ++read;
      EXPECT_EQ(text->size(), file.size);
    }
  }
  std::cout << opened << " of " << iterations << " were opened, and " << read
            << " files read\n";
  EXPECT_GT(opened, 0);
  EXPECT_LT(opened, iterations);
  EXPECT_GT(read, 0);
}

}  // namespace
}  // namespace moengine
