#include "moengine/editor/shape.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "moengine/editor/mesh_builder.h"

namespace moengine {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;

Status Invalid(std::string message) {
  return Status(StatusCode::kInvalidArgument, std::move(message));
}

void AddVertex(SourceGeometry& geometry, const Vec3& position,
               const Vec3& normal, const Vec2& uv) {
  geometry.positions.push_back(position);
  geometry.normals.push_back(glm::normalize(normal));
  geometry.uv[0].push_back(uv);
}

// Two triangles from a square of corners, which are counterclockwise.
void AddSquare(SourceGeometry& geometry, uint32_t a, uint32_t b, uint32_t c,
               uint32_t d) {
  for (const uint32_t index : {a, b, c, a, c, d}) {
    geometry.indices.push_back(index);
  }
}

// ---- Boxes -----------------------------------------------------------------

// A line across one side of a box. `side` is the end that it is close to, and
// `lean` how much the surface is turned to that end there: 0 on the flat part,
// and 1 at the edge, where the next side begins.
struct Line {
  float side = 0;
  float lean = 0;
};

// `flat` is half the width of the part that is not turned.
std::vector<Line> LinesAcross(float bevel, float flat, int segments) {
  if (bevel == 0) return {{-1, 0}, {1, 0}};
  const int steps = std::max(1, segments / 8);
  std::vector<Line> lines;
  lines.reserve(2 * static_cast<size_t>(steps) + 2);
  for (int i = steps; i >= 0; --i) {
    const float step = static_cast<float>(i) / static_cast<float>(steps);
    // Exactly 1, so that the sides meet without a gap.
    lines.push_back({-1, i == steps ? 1 : std::tan(step * kPi / 4)});
  }
  // Without a flat part, both halves share the line in the middle. Triangles
  // without area would have no direction.
  const size_t shared = flat < bevel * 1e-4f ? 1 : 0;
  for (size_t i = lines.size() - shared; i > 0; --i) {
    lines.push_back({1, lines[i - 1].lean});
  }
  return lines;
}

// `right`, `up` and `out` are axes, seen from the front.
void AddSide(SourceGeometry& geometry, const Shape& shape, const Vec3& right,
             const Vec3& up, const Vec3& out) {
  const Vec3 half = shape.size / 2.0f;
  const Vec3 inner = half - Vec3(shape.bevel);
  const std::vector<Line> columns = LinesAcross(
      shape.bevel, glm::dot(inner, glm::abs(right)), shape.segments);
  const std::vector<Line> rows =
      LinesAcross(shape.bevel, glm::dot(inner, glm::abs(up)), shape.segments);
  const auto first = static_cast<uint32_t>(geometry.positions.size());
  for (const Line& row : rows) {
    for (const Line& column : columns) {
      const Vec3 normal =
          glm::normalize(out + right * (column.side * column.lean) +
                         up * (row.side * row.lean));
      const Vec3 position =
          (out + right * column.side + up * row.side) * inner +
          normal * shape.bevel;
      const Vec2 from_middle(
          glm::dot(position, right) / glm::dot(shape.size, glm::abs(right)),
          glm::dot(position, up) / glm::dot(shape.size, glm::abs(up)));
      AddVertex(geometry, position, normal,
                Vec2(0.5f + from_middle.x, 0.5f - from_middle.y));
    }
  }
  const auto width = static_cast<uint32_t>(columns.size());
  for (uint32_t row = 0; row + 1 < rows.size(); ++row) {
    for (uint32_t column = 0; column + 1 < width; ++column) {
      const uint32_t corner = first + row * width + column;
      AddSquare(geometry, corner, corner + 1, corner + width + 1,
                corner + width);
    }
  }
}

StatusOr<SourceGeometry> Box(const Shape& shape) {
  const float smallest = std::min({shape.size.x, shape.size.y, shape.size.z});
  if (shape.bevel > smallest / 2) {
    return Invalid("bevel: at most half of the smallest size");
  }
  const Vec3 x(1, 0, 0);
  const Vec3 y(0, 1, 0);
  const Vec3 z(0, 0, 1);
  SourceGeometry geometry;
  AddSide(geometry, shape, x, y, z);
  AddSide(geometry, shape, -x, y, -z);
  AddSide(geometry, shape, -z, y, x);
  AddSide(geometry, shape, z, y, -x);
  AddSide(geometry, shape, x, -z, y);
  AddSide(geometry, shape, x, z, -y);
  return geometry;
}

// ---- Round shapes ----------------------------------------------------------

// A point of an outline that is turned around the Y axis.
struct OutlinePoint {
  float radius = 0;
  float y = 0;
  Vec2 normal = Vec2(1, 0);  // Away from the axis, and up.
};

// Around the axis, starting at the back. Exact at the end, so that the surface
// closes.
Vec3 Direction(float turn) {
  if (turn >= 1) turn -= 1;
  const float angle = (turn - 0.5f) * 2 * kPi;
  return {std::sin(angle), 0, std::cos(angle)};
}

// From the top to the bottom, as seen from outside.
void AddTurned(SourceGeometry& geometry, std::span<const OutlinePoint> outline,
               int segments) {
  const auto first = static_cast<uint32_t>(geometry.positions.size());
  const auto columns = static_cast<uint32_t>(segments) + 1;
  for (size_t row = 0; row < outline.size(); ++row) {
    const OutlinePoint& point = outline[row];
    for (uint32_t column = 0; column < columns; ++column) {
      float turn = static_cast<float>(column) / static_cast<float>(segments);
      // All columns meet in one point on the axis, where a triangle has only
      // one corner. It is in the middle between the other two.
      if (point.radius == 0) {
        turn += (row == 0 ? 0.5f : -0.5f) / static_cast<float>(segments);
      }
      const Vec3 out = Direction(turn < 0 ? turn + 1 : turn);
      AddVertex(geometry, out * point.radius + Vec3(0, point.y, 0),
                out * point.normal.x + Vec3(0, point.normal.y, 0),
                Vec2(turn, static_cast<float>(row) /
                               static_cast<float>(outline.size() - 1)));
    }
  }
  for (uint32_t row = 0; row + 1 < outline.size(); ++row) {
    for (uint32_t column = 0; column + 1 < columns; ++column) {
      const uint32_t top = first + row * columns + column;
      const uint32_t bottom = top + columns;
      if (outline[row + 1].radius > 0) {
        for (const uint32_t index : {top, bottom, bottom + 1}) {
          geometry.indices.push_back(index);
        }
      }
      if (outline[row].radius > 0) {
        for (const uint32_t index : {top, bottom + 1, top + 1}) {
          geometry.indices.push_back(index);
        }
      }
    }
  }
}

// A round end of a cylinder or cone. `side` is 1 for the top, -1 for the
// bottom.
void AddDisk(SourceGeometry& geometry, float radius, float y, float side,
             int segments) {
  if (radius == 0) return;
  const auto first = static_cast<uint32_t>(geometry.positions.size());
  const Vec3 normal(0, side, 0);
  AddVertex(geometry, Vec3(0, y, 0), normal, Vec2(0.5f));
  for (int i = 0; i < segments; ++i) {
    const Vec3 out =
        Direction(static_cast<float>(i) / static_cast<float>(segments));
    AddVertex(geometry, out * radius + Vec3(0, y, 0), normal,
              Vec2(0.5f + out.x / 2, 0.5f + side * out.z / 2));
  }
  const auto count = static_cast<uint32_t>(segments);
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t here = first + 1 + i;
    const uint32_t next = first + 1 + (i + 1) % count;
    geometry.indices.push_back(first);
    geometry.indices.push_back(side > 0 ? here : next);
    geometry.indices.push_back(side > 0 ? next : here);
  }
}

// From the top to the bottom, with `middle` between the two round ends.
std::vector<OutlinePoint> RoundOutline(float radius, float middle,
                                       int segments) {
  const int steps = std::max(1, segments / 4);
  std::vector<OutlinePoint> outline;
  outline.reserve(2 * static_cast<size_t>(steps) + 2);
  for (const float side : {1.0f, -1.0f}) {
    for (int i = 0; i <= steps; ++i) {
      // A sphere has its widest circle only once.
      if (side < 0 && i == 0 && middle == 0) continue;
      const int from_pole = side > 0 ? i : steps - i;
      const float angle =
          static_cast<float>(from_pole) / static_cast<float>(steps) * kPi / 2;
      const Vec2 normal(from_pole == 0 ? 0 : std::sin(angle),
                        from_pole == steps ? 0 : side * std::cos(angle));
      outline.push_back({.radius = normal.x * radius,
                         .y = normal.y * radius + side * middle / 2,
                         .normal = normal});
    }
  }
  return outline;
}

SourceGeometry Cone(const Shape& shape, float top) {
  const float bottom_radius = shape.size.x / 2;
  const float top_radius = bottom_radius * top;
  const float half = shape.size.y / 2;
  const Vec2 normal =
      glm::normalize(Vec2(shape.size.y, bottom_radius - top_radius));
  const std::array outline = {
      OutlinePoint{.radius = top_radius, .y = half, .normal = normal},
      OutlinePoint{.radius = bottom_radius, .y = -half, .normal = normal}};
  SourceGeometry geometry;
  AddTurned(geometry, outline, shape.segments);
  AddDisk(geometry, top_radius, half, 1, shape.segments);
  AddDisk(geometry, bottom_radius, -half, -1, shape.segments);
  return geometry;
}

StatusOr<SourceGeometry> Capsule(const Shape& shape) {
  if (shape.size.y < shape.size.x) {
    return Invalid("size: a capsule is at least as high as it is wide");
  }
  SourceGeometry geometry;
  AddTurned(geometry,
            RoundOutline(shape.size.x / 2, shape.size.y - shape.size.x,
                         shape.segments),
            shape.segments);
  return geometry;
}

StatusOr<SourceGeometry> Ring(const Shape& shape) {
  const float thickness = shape.size.y / 2;
  const float middle = shape.size.x / 2 - thickness;
  if (middle <= thickness) {
    return Invalid("size: a ring is less than half as high as it is wide");
  }
  const int steps = std::max(3, shape.segments / 2);
  std::vector<OutlinePoint> outline;
  outline.reserve(static_cast<size_t>(steps) + 1);
  for (int i = 0; i <= steps; ++i) {
    // The last point is exactly the first one.
    const float angle =
        static_cast<float>(i % steps) / static_cast<float>(steps) * 2 * kPi;
    const Vec2 normal(std::cos(angle), -std::sin(angle));
    outline.push_back({.radius = middle + normal.x * thickness,
                       .y = normal.y * thickness,
                       .normal = normal});
  }
  SourceGeometry geometry;
  AddTurned(geometry, outline, shape.segments);
  return geometry;
}

SourceGeometry Plane(const Shape& shape) {
  SourceGeometry geometry;
  for (const Vec2 corner : {Vec2(0, 1), Vec2(1, 1), Vec2(1, 0), Vec2(0, 0)}) {
    AddVertex(geometry,
              Vec3((corner.x - 0.5f) * shape.size.x, 0,
                   (corner.y - 0.5f) * shape.size.z),
              Vec3(0, 1, 0), corner);
  }
  AddSquare(geometry, 0, 1, 2, 3);
  return geometry;
}

StatusOr<SourceGeometry> Geometry(const Shape& shape) {
  switch (shape.shape) {
    case ShapeKind::kBox:
      return Box(shape);
    case ShapeKind::kSphere: {
      // Round at first, with a height of its own after that.
      Shape capsule = shape;
      capsule.size.y = shape.size.x;
      MO_ASSIGN_OR_RETURN(SourceGeometry geometry, Capsule(capsule));
      const float stretch = shape.size.y / shape.size.x;
      for (Vec3& position : geometry.positions) position.y *= stretch;
      for (Vec3& normal : geometry.normals) {
        normal.y /= stretch;
        normal = glm::normalize(normal);
      }
      return geometry;
    }
    case ShapeKind::kCylinder:
      return Cone(shape, 1);
    case ShapeKind::kCone:
      return Cone(shape, shape.top);
    case ShapeKind::kCapsule:
      return Capsule(shape);
    case ShapeKind::kRing:
      return Ring(shape);
    case ShapeKind::kPlane:
      return Plane(shape);
  }
  return Status(StatusCode::kInternal, "unknown shape");
}

bool IsTurned(ShapeKind shape) {
  return shape != ShapeKind::kBox && shape != ShapeKind::kPlane;
}

}  // namespace

void RegisterShapeTypes(TypeRegistry& types) {
  types.Enum<ShapeKind>("ShapeKind")
      .Value("box", ShapeKind::kBox)
      .Value("sphere", ShapeKind::kSphere)
      .Value("cylinder", ShapeKind::kCylinder)
      .Value("cone", ShapeKind::kCone)
      .Value("capsule", ShapeKind::kCapsule)
      .Value("plane", ShapeKind::kPlane)
      .Value("ring", ShapeKind::kRing);
  types.Struct<Shape>("Shape")
      .Doc("A mesh with its middle at the origin of the entity.")
      .Field("shape", &Shape::shape)
      .Doc(
          "Cylinders, cones, capsules and rings are upright, around the Y "
          "axis. A plane faces up.")
      .Field("size", &Shape::size)
      .Doc("From end to end, as in BoxCollider. A plane ignores the height.")
      .Range(0.001, 10000)
      .Unit("m")
      .Field("bevel", &Shape::bevel)
      .Doc("Rounds the edges of a box, by this radius.")
      .Range(0, 5000)
      .Unit("m")
      .Field("top", &Shape::top)
      .Doc("How wide the top of a cone is, compared to the bottom.")
      .Range(0, 1)
      .Field("segments", &Shape::segments)
      .Doc(
          "How finely it is round. A cone with 4 is a pyramid, and a cylinder "
          "with 6 has six sides.")
      .Range(3, 256)
      .Field("smooth", &Shape::smooth)
      .Doc("Hides the segments. Otherwise each has flat light.");
}

StatusOr<Mesh> BuildShape(const Shape& shape) {
  MO_ASSIGN_OR_RETURN(SourceGeometry geometry, Geometry(shape));
  if (IsTurned(shape.shape) && shape.size.z != shape.size.x) {
    const float stretch = shape.size.z / shape.size.x;
    for (Vec3& position : geometry.positions) position.z *= stretch;
    for (Vec3& normal : geometry.normals) {
      normal.z /= stretch;
      normal = glm::normalize(normal);
    }
  }
  // Then each triangle gets its own.
  if (!shape.smooth) geometry.normals.clear();
  return BuildMesh(std::span(&geometry, 1));
}

}  // namespace moengine
