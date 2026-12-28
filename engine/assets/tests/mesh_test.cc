#include "moengine/assets/mesh.h"

#include <gtest/gtest.h>

#include <functional>
#include <limits>
#include <string>
#include <vector>

#include "moengine/assets/binary.h"
#include "moengine/assets/cooked_file.h"

namespace moengine {
namespace {

Mesh MakeMesh() {
  Mesh mesh;
  for (int i = 0; i < 5; ++i) {
    const auto x = static_cast<float>(i);
    mesh.vertices.push_back({.position = {x, -x, 2 * x}, .uv = {Vec2(x), {}}});
  }
  mesh.indices = {0, 1, 2, 2, 3, 4};
  mesh.submeshes = {{.first_index = 0, .index_count = 3, .material_slot = 1},
                    {.first_index = 3, .index_count = 3, .material_slot = 0}};
  return mesh;
}

TEST(MeshTest, SurvivesSaving) {
  const Mesh mesh = MakeMesh();
  const auto decoded = DecodeMesh(EncodeMesh(mesh));
  ASSERT_EQ(decoded.status(), OkStatus());
  EXPECT_EQ(decoded->vertices, mesh.vertices);
  EXPECT_EQ(decoded->indices, mesh.indices);
  ASSERT_EQ(decoded->submeshes.size(), 2);
  EXPECT_EQ(decoded->submeshes[1].first_index, 3);
  EXPECT_EQ(decoded->submeshes[1].index_count, 3);
  EXPECT_EQ(decoded->submeshes[0].material_slot, 1);
  EXPECT_EQ(decoded->submeshes[1].bounds.min, Vec3(2, -4, 4));
  EXPECT_EQ(decoded->submeshes[1].bounds.max, Vec3(4, -2, 8));
}

TEST(MeshTest, MayBeEmpty) {
  const auto decoded = DecodeMesh(EncodeMesh({}));
  ASSERT_EQ(decoded.status(), OkStatus());
  EXPECT_TRUE(decoded->vertices.empty());
}

// With a correct checksum, as from a faulty importer.
TEST(MeshTest, RefusesInvalidContent) {
  // One vertex and one triangle, changed by `change`.
  struct Content {
    uint64_t vertices = 1;
    uint32_t streams = 1;
    uint32_t stream = 1;
    float x = 0;
    uint32_t index = 0;
    uint32_t first = 0;
    uint32_t count = 3;
    uint32_t slot = 0;
    std::string rest;
  };
  const auto decode = [](const std::function<void(Content&)>& change) {
    Content content;
    change(content);
    BinaryWriter writer;
    writer.U64(content.vertices);
    writer.U32(content.streams);
    writer.U32(content.stream);
    writer.F32(content.x);
    writer.Bytes(std::string(60, '\0'));
    writer.U64(3);
    for (int i = 0; i < 3; ++i) writer.U32(content.index);
    writer.U64(1);
    writer.U32(content.first);
    writer.U32(content.count);
    writer.U32(content.slot);
    writer.Bytes(content.rest);
    return DecodeMesh(EncodeCookedFile(AssetType::kMesh, 1, writer.data()))
        .status()
        .code();
  };
  EXPECT_EQ(decode([](Content&) {}), StatusCode::kOk);
  const std::vector<std::function<void(Content&)>> mistakes = {
      [](Content& c) { c.vertices = 2; },
      [](Content& c) { c.vertices = uint64_t{1} << 60; },
      [](Content& c) { c.streams = 2; },
      [](Content& c) { c.stream = 7; },
      [](Content& c) { c.x = std::numeric_limits<float>::quiet_NaN(); },
      [](Content& c) { c.index = 1; },
      [](Content& c) { c.first = 1; },
      [](Content& c) { c.first = 0xFFFFFFFF; },
      [](Content& c) { c.count = 2; },
      [](Content& c) { c.count = 0; },
      [](Content& c) { c.count = 6; },
      [](Content& c) { c.slot = kMaxMaterialSlots; },
      [](Content& c) { c.rest = "x"; },
  };
  for (size_t i = 0; i < mistakes.size(); ++i) {
    EXPECT_EQ(decode(mistakes[i]), StatusCode::kDataLoss) << i;
  }
}

TEST(MeshDeathTest, RefusesToWriteInvalidMeshes) {
  Mesh mesh = MakeMesh();
  mesh.indices[0] = 5;
  EXPECT_DEATH(EncodeMesh(mesh), "there is no vertex 5");
}

}  // namespace
}  // namespace moengine
