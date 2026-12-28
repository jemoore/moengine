// Cooked meshes.

#ifndef MOENGINE_ASSETS_MESH_H_
#define MOENGINE_ASSETS_MESH_H_

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/core/status.h"

namespace moengine {

// Read by the GPU and written to files as it is, so any change needs a new
// version of the format.
struct Vertex {
  Vec3 position = Vec3(0);
  Vec3 normal = Vec3(0, 0, 1);
  // Along the first texture coordinate. The other direction, up in a normal
  // map, is cross(normal, tangent) * w, with w being 1 or -1.
  Vec4 tangent = Vec4(1, 0, 0, 1);
  std::array<Vec2, 2> uv = {Vec2(0), Vec2(0)};  // (0, 0) is the top left.
  // Linear, with 65535 meaning 1.
  std::array<uint16_t, 4> color = {65535, 65535, 65535, 65535};

  friend bool operator==(const Vertex&, const Vertex&) = default;
};

// A part of a mesh with one material.
struct Submesh {
  uint32_t first_index = 0;
  uint32_t index_count = 0;
  // Which of the materials of a MeshRenderer it uses.
  uint32_t material_slot = 0;
  Aabb bounds;  // Not stored, but calculated by DecodeMesh.
};

inline constexpr uint32_t kMaxMaterialSlots = 256;

struct Mesh {
  std::vector<Vertex> vertices;
  // Three per triangle, counterclockwise when seen from the front.
  std::vector<uint32_t> indices;
  std::vector<Submesh> submeshes;
};

// The smallest box around the vertices that `submesh` uses.
Aabb SubmeshBounds(const Mesh& mesh, const Submesh& submesh);

// Returns a cooked file. `mesh` must be valid: finite positions, indices of
// existing vertices, and submeshes of whole triangles within the indices.
std::string EncodeMesh(const Mesh& mesh);

// `file` may be damaged. The result is always valid.
StatusOr<Mesh> DecodeMesh(std::string_view file);

}  // namespace moengine

#endif  // MOENGINE_ASSETS_MESH_H_
