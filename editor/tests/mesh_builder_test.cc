#include "moengine/editor/mesh_builder.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <limits>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

Mesh Build(const SourceGeometry& part) {
  auto mesh = BuildMesh({&part, 1});
  EXPECT_EQ(mesh.status(), OkStatus());
  if (!mesh.ok()) return {};
  EXPECT_EQ(DecodeMesh(EncodeMesh(*mesh)).status(), OkStatus());
  return *std::move(mesh);
}

std::string ErrorOf(const SourceGeometry& part) {
  return BuildMesh({&part, 1}).status().ToString();
}

// The x coordinates of the corners, which name the positions.
std::vector<float> Corners(const Mesh& mesh) {
  std::vector<float> result;
  result.reserve(mesh.indices.size());
  for (const uint32_t index : mesh.indices) {
    result.push_back(mesh.vertices[index].position.x);
  }
  return result;
}

std::vector<Vec3> NumberedPositions(int count) {
  std::vector<Vec3> positions;
  for (int i = 0; i < count; ++i) {
    const auto x = static_cast<float>(i);
    positions.emplace_back(x, i % 2, x * x);
  }
  return positions;
}

// Faces +Z, with an upright image on it.
SourceGeometry Quad() {
  return {.positions = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}},
          .normals = std::vector<Vec3>(4, Vec3(0, 0, 1)),
          .uv = {{{{0, 1}, {1, 1}, {1, 0}, {0, 0}}, {}}},
          .indices = {0, 1, 2, 0, 2, 3}};
}

void ExpectNear(const Vec4& actual, const Vec4& expected) {
  EXPECT_LT(glm::length(actual - expected), 1e-5f)
      << actual.x << " " << actual.y << " " << actual.z << " " << actual.w;
}

TEST(BuildMeshTest, ConvertsToTriangleLists) {
  SourceGeometry part{.topology = Topology::kTriangleStrip,
                      .positions = NumberedPositions(5)};
  EXPECT_THAT(Corners(Build(part)), ElementsAre(0, 1, 2, 1, 3, 2, 2, 3, 4));
  part.topology = Topology::kTriangleFan;
  EXPECT_THAT(Corners(Build(part)), ElementsAre(1, 2, 0, 2, 3, 0, 3, 4, 0));
  part.topology = Topology::kTriangles;
  part.indices = {4, 3, 2, 0, 1, 1};  // The second one is no triangle.
  EXPECT_THAT(Corners(Build(part)), ElementsAre(4, 3, 2));
}

TEST(BuildMeshTest, AcceptsPartsWithoutTriangles) {
  for (const Topology topology :
       {Topology::kTriangles, Topology::kTriangleStrip,
        Topology::kTriangleFan}) {
    EXPECT_THAT(Build({.topology = topology}).submeshes, IsEmpty());
  }
  EXPECT_THAT(Build({.topology = Topology::kTriangleFan,
                     .positions = NumberedPositions(2)})
                  .submeshes,
              IsEmpty());
}

TEST(BuildMeshTest, MakesOneSubmeshPerPart) {
  SourceGeometry second = Quad();
  second.material_slot = 3;
  const std::vector<SourceGeometry> parts = {Quad(), {}, second};
  const auto mesh = BuildMesh(parts);
  ASSERT_EQ(mesh.status(), OkStatus());
  ASSERT_THAT(mesh->submeshes, SizeIs(2));
  EXPECT_EQ(mesh->submeshes[1].first_index, 6);
  EXPECT_EQ(mesh->submeshes[1].index_count, 6);
  EXPECT_EQ(mesh->submeshes[1].material_slot, 3);
  EXPECT_EQ(mesh->submeshes[1].bounds.max, Vec3(1, 1, 0));
}

TEST(BuildMeshTest, MergesEqualVertices) {
  SourceGeometry part = Quad();
  EXPECT_THAT(Build(part).vertices, SizeIs(4));
  // The same without indices.
  const SourceGeometry quad = Quad();
  part = {};
  for (const uint32_t i : quad.indices) {
    part.positions.push_back(quad.positions[i]);
    part.normals.push_back(quad.normals[i]);
    part.uv[0].push_back(quad.uv[0][i]);
  }
  part.positions[0].x = -0.0f;
  EXPECT_THAT(Build(part).vertices, SizeIs(4));
}

TEST(BuildMeshTest, MakesFlatNormals) {
  // Two sides of a roof, sharing an edge.
  SourceGeometry part{
      .positions = {{0, 1, 0}, {0, 1, 1}, {1, 0, 0}, {-1, 0, 0}},
      .tangents = std::vector<Vec4>(4, Vec4(0, 0, 1, 1)),
      .indices = {0, 1, 2, 0, 3, 1}};
  const Mesh mesh = Build(part);
  EXPECT_THAT(mesh.vertices, SizeIs(6));
  const float half = std::sqrt(0.5f);
  const Vec3 right = mesh.vertices[mesh.indices[0]].normal;
  const Vec3 left = mesh.vertices[mesh.indices[3]].normal;
  EXPECT_LT(glm::distance(right, Vec3(half, half, 0)), 1e-5f);
  EXPECT_LT(glm::distance(left, Vec3(-half, half, 0)), 1e-5f);

  // Tiny triangles have a normal too, and those without area get a valid one.
  part = {.positions = {{0, 0, 0}, {1e-30f, 0, 0}, {0, 0, 1e-30f}}};
  EXPECT_LT(glm::distance(Build(part).vertices[0].normal, Vec3(0, -1, 0)),
            1e-5f);
  part = {.positions = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}}};
  EXPECT_NEAR(glm::length(Build(part).vertices[0].normal), 1, 1e-5f);
}

TEST(BuildMeshTest, CalculatesTangents) {
  SourceGeometry part = Quad();
  for (const Vertex& vertex : Build(part).vertices) {
    // To the right in the image, with up being cross(normal, tangent).
    ExpectNear(vertex.tangent, {1, 0, 0, 1});
  }
  for (Vec2& uv : part.uv[0]) uv.x = 1 - uv.x;
  for (const Vertex& vertex : Build(part).vertices) {
    ExpectNear(vertex.tangent, {-1, 0, 0, -1});
  }
}

TEST(BuildMeshTest, KeepsAndRepairsGivenTangents) {
  SourceGeometry part = Quad();
  part.tangents.assign(4, Vec4(0, 2, 1, -1));
  for (const Vertex& vertex : Build(part).vertices) {
    ExpectNear(vertex.tangent, {0, 1, 0, -1});
  }
}

TEST(BuildMeshTest, AlwaysGivesUsableDirections) {
  std::mt19937 random(2);
  const auto number = [&] {
    constexpr std::array<float, 8> kNumbers = {0,     0,      1,    -1,
                                               1e30f, 1e-30f, 0.5f, -3};
    return kNumbers[random() % kNumbers.size()];
  };
  for (int i = 0; i < 3'000; ++i) {
    SourceGeometry part;
    const bool has_normals = random() % 3 != 0;
    const bool has_tangents = random() % 3 == 0;
    const bool has_uv = random() % 3 != 0;
    for (int k = 0; k < 9; ++k) {
      part.positions.emplace_back(number(), number(), number());
      if (has_normals) {
        part.normals.emplace_back(number(), number(), number());
      }
      if (has_tangents) {
        part.tangents.emplace_back(number(), number(), number(), number());
      }
      if (has_uv) part.uv[0].emplace_back(number(), number());
    }
    for (const Vertex& vertex : Build(part).vertices) {
      ASSERT_NEAR(glm::length(vertex.normal), 1, 1e-4f) << i;
      ASSERT_NEAR(glm::length(Vec3(vertex.tangent)), 1, 1e-4f) << i;
      ASSERT_NEAR(glm::dot(vertex.normal, Vec3(vertex.tangent)), 0, 1e-3f) << i;
      ASSERT_EQ(std::abs(vertex.tangent.w), 1) << i;
    }
  }
}

TEST(BuildMeshTest, KeepsColorsAndTextureCoordinates) {
  SourceGeometry part = Quad();
  part.uv[1].assign(4, Vec2(5, -6));
  part.colors.assign(4, Vec4(0, 0.5f, 2, 1));
  const Mesh mesh = Build(part);
  EXPECT_EQ(mesh.vertices[0].uv[1], Vec2(5, -6));
  EXPECT_THAT(mesh.vertices[0].color, ElementsAre(0, 32768, 65535, 65535));
  EXPECT_THAT(Build(Quad()).vertices[0].color,
              ElementsAre(65535, 65535, 65535, 65535));
}

// A cone whose tip is shared by all triangles. MikkTSpace alone would use as
// many levels of recursion.
TEST(BuildMeshTest, SurvivesManyTrianglesAroundOnePoint) {
  constexpr int kCount = 300'000;
  SourceGeometry part{.topology = Topology::kTriangleFan};
  part.positions.emplace_back(0, 0, 0);
  part.uv[0].emplace_back(0, 0);
  for (int i = 0; i < kCount; ++i) {
    const float angle = static_cast<float>(i) / kCount * 6;
    part.positions.emplace_back(std::cos(angle), std::sin(angle), 0);
    part.uv[0].emplace_back(std::cos(angle), std::sin(angle));
  }
  part.normals.assign(part.positions.size(), Vec3(0, 0, 1));
  EXPECT_THAT(Build(part).submeshes, SizeIs(1));
}

TEST(BuildMeshTest, RefusesInvalidGeometry) {
  SourceGeometry part = Quad();
  part.indices[2] = 4;
  EXPECT_THAT(ErrorOf(part), HasSubstr("there is no vertex 4"));
  part = Quad();
  part.indices.pop_back();
  EXPECT_THAT(ErrorOf(part), HasSubstr("not whole triangles"));
  part = Quad();
  part.normals.pop_back();
  EXPECT_THAT(ErrorOf(part), HasSubstr("3 normals for 4 positions"));
  part = Quad();
  part.uv[1].resize(5);
  EXPECT_THAT(ErrorOf(part), HasSubstr("texture coordinates"));
  part = Quad();
  part.positions[3].y = std::numeric_limits<float>::infinity();
  EXPECT_THAT(ErrorOf(part), HasSubstr("invalid number"));
  part = Quad();
  part.material_slot = kMaxMaterialSlots;
  EXPECT_THAT(ErrorOf(part), HasSubstr("too many materials"));
}

// MikkTSpace divides by the size of the mesh. The asan preset detects it.
TEST(BuildMeshTest, SurvivesExtremeSizes) {
  for (const float size : {0.0f, 1e-45f, 1e-20f, 1e20f, 3e38f}) {
    SourceGeometry part;
    part.positions = {{-size, 0, 0}, {size, 0, 0}, {size, size, 0}};
    part.uv[0] = {{0, 0}, {1, 0}, {1, 1}};
    const auto mesh = BuildMesh({&part, 1});
    ASSERT_EQ(mesh.status(), OkStatus()) << size;
    for (const Vertex& vertex : mesh->vertices) {
      EXPECT_NEAR(glm::length(Vec3(vertex.tangent)), 1, 1e-5f) << size;
      EXPECT_NEAR(glm::dot(Vec3(vertex.tangent), vertex.normal), 0, 1e-5f)
          << size;
    }
  }
}

}  // namespace
}  // namespace moengine
