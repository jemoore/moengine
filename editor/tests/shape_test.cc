#include "moengine/editor/shape.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "moengine/core/file_system.h"
#include "moengine/editor/shape_importer.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::HasSubstr;
using testing::SizeIs;

constexpr float kPi = std::numbers::pi_v<float>;

Aabb BoundsOf(const Mesh& mesh) {
  Aabb bounds;
  for (const Vertex& vertex : mesh.vertices) bounds.Include(vertex.position);
  return bounds;
}

std::array<Vertex, 3> Triangle(const Mesh& mesh, size_t first) {
  return {mesh.vertices[mesh.indices[first]],
          mesh.vertices[mesh.indices[first + 1]],
          mesh.vertices[mesh.indices[first + 2]]};
}

// Of a closed mesh. Negative if it is inside out.
float VolumeOf(const Mesh& mesh) {
  float volume = 0;
  for (size_t i = 0; i < mesh.indices.size(); i += 3) {
    const auto [a, b, c] = Triangle(mesh, i);
    volume += glm::dot(a.position, glm::cross(b.position, c.position)) / 6;
  }
  return volume;
}

// How many edges have no triangle on their other side.
size_t OpenEdges(const Mesh& mesh) {
  // Exactly equal, because one could see through the smallest gap.
  using Point = std::tuple<float, float, float>;
  const auto point = [](const Vertex& vertex) {
    return Point(vertex.position.x, vertex.position.y, vertex.position.z);
  };
  std::map<std::pair<Point, Point>, int> edges;
  for (size_t i = 0; i < mesh.indices.size(); i += 3) {
    const std::array<Vertex, 3> corners = Triangle(mesh, i);
    for (size_t j = 0; j < 3; ++j) {
      const Point from = point(corners[j]);
      const Point to = point(corners[(j + 1) % 3]);
      if (from < to) ++edges[{from, to}];
      if (to < from) --edges[{to, from}];
    }
  }
  size_t open = 0;
  for (const auto& [edge, count] : edges) open += count != 0 ? 1 : 0;
  return open;
}

struct Case {
  std::string name;
  Shape shape;
  float volume = 0;  // Of the perfect shape.
};

class ShapeTest : public testing::TestWithParam<Case> {};

TEST_P(ShapeTest, IsClosedAndHasItsSize) {
  const auto& [name, shape, volume] = GetParam();
  const StatusOr<Mesh> mesh = BuildShape(shape);
  ASSERT_EQ(mesh.status(), OkStatus());
  const Aabb bounds = BoundsOf(*mesh);
  EXPECT_LT(glm::length(bounds.Center()), 0.02f);
  // Polygons are a little smaller than what they stand for.
  const Vec3 difference = shape.size - bounds.Extents() * 2.0f;
  EXPECT_LT(std::max({difference.x, difference.y, difference.z}), 0.05f);
  EXPECT_GT(std::min({difference.x, difference.y, difference.z}), -0.001f);
  EXPECT_EQ(OpenEdges(*mesh), 0);
  EXPECT_NEAR(VolumeOf(*mesh) / volume, 1, 0.03f);
}

// Light would otherwise come from the wrong side.
TEST_P(ShapeTest, HasNormalsThatFitTheSurface) {
  for (const bool smooth : {true, false}) {
    Shape shape = GetParam().shape;
    shape.smooth = smooth;
    const StatusOr<Mesh> mesh = BuildShape(shape);
    ASSERT_EQ(mesh.status(), OkStatus());
    float worst = 1;
    for (size_t i = 0; i < mesh->indices.size(); i += 3) {
      const std::array<Vertex, 3> corners = Triangle(*mesh, i);
      const Vec3 normal =
          glm::normalize(glm::cross(corners[1].position - corners[0].position,
                                    corners[2].position - corners[0].position));
      for (const Vertex& corner : corners) {
        EXPECT_NEAR(glm::length(corner.normal), 1, 1e-3f);
        worst = std::min(worst, glm::dot(corner.normal, normal));
      }
    }
    EXPECT_GT(worst, smooth ? 0.9f : 0.999f);
  }
}

INSTANTIATE_TEST_SUITE_P(
    All, ShapeTest,
    testing::Values(
        Case{"Box", {.size = Vec3(1, 2, 3)}, 6},
        // The edges lose a little.
        Case{"RoundedBox", {.size = Vec3(1, 2, 3), .bevel = 0.1f}, 5.949f},
        Case{"Cushion",
             {.size = Vec3(1), .bevel = 0.5f, .segments = 64},
             kPi / 6},
        Case{"Sphere",
             {.shape = ShapeKind::kSphere, .size = Vec3(1, 2, 3)},
             kPi},
        Case{"Cylinder",
             {.shape = ShapeKind::kCylinder, .size = Vec3(1, 2, 3)},
             kPi * 1.5f},
        Case{"Cone",
             {.shape = ShapeKind::kCone, .size = Vec3(1, 2, 1)},
             kPi / 6},
        Case{"CutCone",
             {.shape = ShapeKind::kCone, .size = Vec3(2, 3, 2), .top = 0.5f},
             kPi * 1.75f},
        Case{"Capsule",
             {.shape = ShapeKind::kCapsule, .size = Vec3(1, 3, 1)},
             kPi * 2 / 3},
        Case{"Ring",
             {.shape = ShapeKind::kRing, .size = Vec3(3, 1, 3), .segments = 64},
             2 * kPi * kPi / 4}),
    [](const testing::TestParamInfo<Case>& test) { return test.param.name; });

TEST(BuildShapeTest, MakesPyramidsAndOtherShapesWithCorners) {
  const auto pyramid =
      BuildShape({.shape = ShapeKind::kCone, .segments = 4, .smooth = false});
  ASSERT_EQ(pyramid.status(), OkStatus());
  EXPECT_THAT(pyramid->indices, SizeIs(3 * (4 + 4)));
  EXPECT_EQ(OpenEdges(*pyramid), 0);
  const auto triangle =
      BuildShape({.shape = ShapeKind::kCylinder, .segments = 3});
  ASSERT_EQ(triangle.status(), OkStatus());
  EXPECT_EQ(OpenEdges(*triangle), 0);
}

TEST(BuildShapeTest, MakesPlanesThatFaceUp) {
  const auto mesh =
      BuildShape({.shape = ShapeKind::kPlane, .size = Vec3(4, 9, 2)});
  ASSERT_EQ(mesh.status(), OkStatus());
  EXPECT_THAT(mesh->indices, SizeIs(6));
  EXPECT_EQ(BoundsOf(*mesh).Extents(), Vec3(2, 0, 1));
  const auto [a, b, c] = Triangle(*mesh, 0);
  EXPECT_GT(glm::cross(b.position - a.position, c.position - a.position).y, 0);
  EXPECT_EQ(a.normal, Vec3(0, 1, 0));
}

// So that a texture is neither mirrored nor upside down.
TEST(BuildShapeTest, PutsTexturesTheRightWayUp) {
  for (const ShapeKind kind :
       {ShapeKind::kBox, ShapeKind::kSphere, ShapeKind::kCylinder}) {
    const auto mesh = BuildShape({.shape = kind});
    ASSERT_EQ(mesh.status(), OkStatus());
    for (size_t i = 0; i < mesh->indices.size(); i += 3) {
      const auto [a, b, c] = Triangle(*mesh, i);
      const Vec2 first = b.uv[0] - a.uv[0];
      const Vec2 second = c.uv[0] - a.uv[0];
      // Counterclockwise, with the second coordinate going down.
      EXPECT_LT(first.x * second.y - first.y * second.x, 0);
      if (std::abs(a.normal.y) < 0.5f && a.position.y > b.position.y + 0.01f) {
        EXPECT_LT(a.uv[0].y, b.uv[0].y);
      }
    }
  }
}

TEST(BuildShapeTest, RefusesWhatDoesNotFit) {
  EXPECT_THAT(BuildShape({.bevel = 0.6f}).status().message(),
              HasSubstr("bevel"));
  EXPECT_THAT(BuildShape({.shape = ShapeKind::kCapsule, .size = Vec3(2, 1, 2)})
                  .status()
                  .message(),
              HasSubstr("capsule"));
  EXPECT_THAT(BuildShape({.shape = ShapeKind::kRing, .size = Vec3(1)})
                  .status()
                  .message(),
              HasSubstr("ring"));
}

// The smallest and largest values that the fields allow.
TEST(BuildShapeTest, SurvivesExtremes) {
  for (const ShapeKind kind :
       {ShapeKind::kBox, ShapeKind::kSphere, ShapeKind::kCylinder,
        ShapeKind::kCone, ShapeKind::kCapsule, ShapeKind::kPlane,
        ShapeKind::kRing}) {
    for (const Vec3 size : {Vec3(0.001f), Vec3(10000), Vec3(0.001f, 10000, 1),
                            Vec3(10000, 0.001f, 0.001f)}) {
      for (const int segments : {3, 256}) {
        const auto mesh =
            BuildShape({.shape = kind, .size = size, .segments = segments});
        if (!mesh.ok()) continue;
        for (const Vertex& vertex : mesh->vertices) {
          EXPECT_TRUE(std::isfinite(glm::length(vertex.normal)));
          EXPECT_NEAR(glm::length(vertex.normal), 1, 1e-3f);
        }
      }
    }
  }
}

TEST(ShapeImporterTest, ReportsMistakes) {
  const TempDir dir;
  const FileSystem files = *FileSystem::Open(dir.path());
  const auto import = [&](const std::string& source,
                          const Json& settings = Json::object()) {
    ImportContext context(files, AssetId::Random(), "assets/a.mesh.json",
                          source, settings);
    return ShapeImporter().Import(context).status();
  };
  EXPECT_EQ(import("{}"), OkStatus());
  EXPECT_FALSE(import("{").ok());
  EXPECT_THAT(import(R"({"shape": "cub"})").message(), HasSubstr("shape"));
  EXPECT_THAT(import(R"({"size": [0, 1, 1]})").message(), HasSubstr("size"));
  EXPECT_THAT(import(R"({"bevel": 3})").message(), HasSubstr("bevel"));
  EXPECT_THAT(import("{}", {{"a", 1}}).message(), HasSubstr("settings"));
}

}  // namespace
}  // namespace moengine
