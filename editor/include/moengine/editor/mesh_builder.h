// Turns geometry from files into meshes that the renderer can use.

#ifndef MOENGINE_EDITOR_MESH_BUILDER_H_
#define MOENGINE_EDITOR_MESH_BUILDER_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "moengine/assets/mesh.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"

namespace moengine {

enum class Topology {
  kTriangles,
  kTriangleStrip,
  kTriangleFan,
};

// Geometry with one material. Lists other than `positions` may be empty if the
// file has no such data. Otherwise they have one item per position.
struct SourceGeometry {
  Topology topology = Topology::kTriangles;
  std::vector<Vec3> positions;
  std::vector<Vec3> normals;
  std::vector<Vec4> tangents;
  std::array<std::vector<Vec2>, 2> uv;
  std::vector<Vec4> colors;       // Linear.
  std::vector<uint32_t> indices;  // If empty, positions are used in order.
  uint32_t material_slot = 0;
};

inline constexpr size_t kMaxMeshIndices = 100'000'000;

// Makes one mesh with a submesh for each part that has triangles. The input may
// be invalid, which gives an error.
//
// Without normals, each triangle becomes flat. Without tangents, or if normals
// are missing too, they come from MikkTSpace and the first texture coordinates,
// like those that tools use to make normal maps. Equal vertices are merged, and
// triangles that repeat an index are dropped.
StatusOr<Mesh> BuildMesh(std::span<const SourceGeometry> parts);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_MESH_BUILDER_H_
