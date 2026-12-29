#include "moengine/editor/mesh_builder.h"

#include <mikktspace.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>

#include "moengine/assets/content_hash.h"

namespace moengine {
namespace {

Status Invalid(std::string message) {
  return Status(StatusCode::kInvalidArgument, std::move(message));
}

template <typename Vector>
bool IsFinite(const Vector& value) {
  for (int i = 0; i < Vector::length(); ++i) {
    if (!std::isfinite(value[i])) return false;
  }
  return true;
}

template <typename Vector>
Status CheckList(const std::vector<Vector>& values, size_t positions,
                 std::string_view name) {
  if (values.empty()) return OkStatus();
  if (values.size() != positions) {
    return Invalid(std::format("there are {} {} for {} positions",
                               values.size(), name, positions));
  }
  if (!std::ranges::all_of(values, IsFinite<Vector>)) {
    return Invalid(std::format("the {} contain an invalid number", name));
  }
  return OkStatus();
}

Status CheckGeometry(const SourceGeometry& part) {
  const size_t count = part.positions.size();
  MO_RETURN_IF_ERROR(CheckList(part.positions, count, "positions"));
  MO_RETURN_IF_ERROR(CheckList(part.normals, count, "normals"));
  MO_RETURN_IF_ERROR(CheckList(part.tangents, count, "tangents"));
  MO_RETURN_IF_ERROR(CheckList(part.uv[0], count, "texture coordinates"));
  MO_RETURN_IF_ERROR(CheckList(part.uv[1], count, "texture coordinates"));
  MO_RETURN_IF_ERROR(CheckList(part.colors, count, "colors"));
  if (count > kMaxMeshIndices || part.indices.size() > kMaxMeshIndices) {
    return Status(StatusCode::kResourceExhausted, "the mesh is too large");
  }
  for (const uint32_t index : part.indices) {
    if (index >= count) {
      return Invalid(std::format("there is no vertex {}", index));
    }
  }
  if (part.material_slot >= kMaxMaterialSlots) {
    return Invalid("the mesh has too many materials");
  }
  return OkStatus();
}

// Three indices per triangle.
StatusOr<std::vector<uint32_t>> TriangleList(const SourceGeometry& part) {
  const size_t count =
      part.indices.empty() ? part.positions.size() : part.indices.size();
  const auto at = [&](size_t i) {
    return part.indices.empty() ? static_cast<uint32_t>(i) : part.indices[i];
  };
  std::vector<uint32_t> result;
  const auto add = [&](uint32_t a, uint32_t b, uint32_t c) {
    // Strips use these to jump to another place.
    if (a == b || b == c || c == a) return;
    result.insert(result.end(), {a, b, c});
  };
  switch (part.topology) {
    case Topology::kTriangles:
      if (count % 3 != 0) {
        return Invalid(
            std::format("{} indices are not whole triangles", count));
      }
      for (size_t i = 0; i < count; i += 3) add(at(i), at(i + 1), at(i + 2));
      break;
    case Topology::kTriangleStrip:
      // Every other triangle has the opposite order.
      for (size_t i = 0; i + 2 < count; ++i) {
        add(at(i), at(i + 1 + i % 2), at(i + 2 - i % 2));
      }
      break;
    case Topology::kTriangleFan:
      for (size_t i = 1; i + 1 < count; ++i) add(at(i), at(i + 1), at(0));
      break;
  }
  return result;
}

Vec3 NormalizeOr(const Vec3& value, const Vec3& fallback) {
  // Scaled first, or the length of tiny and huge vectors would be 0 or
  // infinite.
  const float largest =
      std::max({std::abs(value.x), std::abs(value.y), std::abs(value.z)});
  if (!(largest > 0) || !std::isfinite(largest)) return fallback;
  return glm::normalize(value / largest);
}

Vec3 AnyPerpendicular(const Vec3& normal) {
  const Vec3 axis = std::abs(normal.x) < 0.9f ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
  return glm::normalize(axis - normal * glm::dot(axis, normal));
}

// Makes the tangent perpendicular to the normal, with the length 1.
Vec4 FixTangent(const Vec4& tangent, const Vec3& normal) {
  const Vec3 direction = NormalizeOr(Vec3(tangent), Vec3(0));
  const Vec3 rejected = direction - normal * glm::dot(direction, normal);
  // Nearly parallel to the normal, or zero.
  const bool usable = glm::length(rejected) > 1e-3f;
  return {usable ? glm::normalize(rejected) : AnyPerpendicular(normal),
          tangent.w < 0 ? -1.0f : 1.0f};
}

std::array<uint16_t, 4> PackColor(const Vec4& color) {
  std::array<uint16_t, 4> result;
  for (int i = 0; i < 4; ++i) {
    result[static_cast<size_t>(i)] = static_cast<uint16_t>(
        std::lround(std::clamp(color[i], 0.0f, 1.0f) * 65535.0f));
  }
  return result;
}

// One vertex for each corner of each triangle.
std::vector<Vertex> MakeCorners(const SourceGeometry& part,
                                const std::vector<uint32_t>& triangles) {
  std::vector<Vertex> corners;
  corners.reserve(triangles.size());
  for (const uint32_t i : triangles) {
    Vertex vertex{.position = part.positions[i]};
    if (!part.normals.empty()) {
      vertex.normal = NormalizeOr(part.normals[i], vertex.normal);
      if (!part.tangents.empty()) {
        vertex.tangent = FixTangent(part.tangents[i], vertex.normal);
      }
    }
    for (size_t set = 0; set < part.uv.size(); ++set) {
      if (!part.uv[set].empty()) vertex.uv[set] = part.uv[set][i];
    }
    if (!part.colors.empty()) vertex.color = PackColor(part.colors[i]);
    // Equal vertices must have equal bytes, which -0 would prevent.
    vertex.position += 0.0f;
    vertex.normal += 0.0f;
    vertex.uv[0] += 0.0f;
    vertex.uv[1] += 0.0f;
    corners.push_back(vertex);
  }
  return corners;
}

void AddFlatNormals(std::vector<Vertex>& corners) {
  for (size_t i = 0; i < corners.size(); i += 3) {
    const Vec3 u = corners[i + 1].position - corners[i].position;
    const Vec3 v = corners[i + 2].position - corners[i].position;
    // Normalizing first keeps the product of tiny or huge edges in range.
    const Vec3 normal = NormalizeOr(
        glm::cross(NormalizeOr(u, Vec3(0)), NormalizeOr(v, Vec3(0))),
        Vec3(0, 0, 1));
    for (size_t k = 0; k < 3; ++k) corners[i + k].normal = normal + 0.0f;
  }
}

struct BytesHash {
  size_t operator()(const std::string_view& bytes) const {
    const ContentHash hash = HashContent(bytes);
    size_t result = 0;
    for (size_t i = 0; i < sizeof(result); ++i) {
      result = result << 8 | hash.bytes[i];
    }
    return result;
  }
};

// Whether some point is shared by so many triangles that MikkTSpace, which
// calls itself once for each, could run out of stack.
bool HasCrowdedPoint(const std::vector<Vertex>& corners) {
  constexpr size_t kMostTriangles = 5'000;
  if (corners.size() <= kMostTriangles) return false;
  std::unordered_map<std::string_view, size_t, BytesHash> uses;
  for (const Vertex& corner : corners) {
    // MikkTSpace compares position, normal and texture coordinates. Comparing
    // only positions finds all of these cases, and rarely others.
    const std::string_view bytes(
        reinterpret_cast<const char*>(&corner.position), sizeof(Vec3));
    if (++uses[bytes] > kMostTriangles) return true;
  }
  return false;
}

// Whether the size of the mesh is neither zero nor infinite. MikkTSpace divides
// by it, and converts the result to an integer.
bool HasUsableSize(const std::vector<Vertex>& corners) {
  Vec3 min = corners[0].position;
  Vec3 max = min;
  for (const Vertex& corner : corners) {
    min = glm::min(min, corner.position);
    max = glm::max(max, corner.position);
  }
  const Vec3 size = max - min;
  return IsFinite(size) && size != Vec3(0);
}

Vertex& CornerOf(const SMikkTSpaceContext* context, int face, int corner) {
  auto& corners = *static_cast<std::vector<Vertex>*>(context->m_pUserData);
  return corners[static_cast<size_t>(face) * 3 + static_cast<size_t>(corner)];
}

Status AddTangents(std::vector<Vertex>& corners) {
  SMikkTSpaceInterface callbacks = {};
  callbacks.m_getNumFaces = [](const SMikkTSpaceContext* context) {
    return static_cast<int>(
        static_cast<std::vector<Vertex>*>(context->m_pUserData)->size() / 3);
  };
  callbacks.m_getNumVerticesOfFace = [](const SMikkTSpaceContext*, int) {
    return 3;
  };
  callbacks.m_getPosition = [](const SMikkTSpaceContext* context, float out[],
                               int face, int corner) {
    const Vec3& position = CornerOf(context, face, corner).position;
    for (int i = 0; i < 3; ++i) out[i] = position[i];
  };
  callbacks.m_getNormal = [](const SMikkTSpaceContext* context, float out[],
                             int face, int corner) {
    const Vec3& normal = CornerOf(context, face, corner).normal;
    for (int i = 0; i < 3; ++i) out[i] = normal[i];
  };
  callbacks.m_getTexCoord = [](const SMikkTSpaceContext* context, float out[],
                               int face, int corner) {
    const Vec2& uv = CornerOf(context, face, corner).uv[0];
    out[0] = uv.x;
    // Up in the image, as in normal maps, while our coordinate goes down.
    out[1] = 1.0f - uv.y;
  };
  callbacks.m_setTSpaceBasic = [](const SMikkTSpaceContext* context,
                                  const float tangent[], float sign, int face,
                                  int corner) {
    CornerOf(context, face, corner).tangent = {tangent[0], tangent[1],
                                               tangent[2], sign};
  };
  const SMikkTSpaceContext context = {.m_pInterface = &callbacks,
                                      .m_pUserData = &corners};
  if (genTangSpaceDefault(&context) == 0) {
    return Status(StatusCode::kInternal, "cannot calculate tangents");
  }
  return OkStatus();
}

// Adds `corners` to the mesh, using equal ones only once.
void AppendMerged(const std::vector<Vertex>& corners, uint32_t material_slot,
                  Mesh& mesh) {
  const auto first = static_cast<uint32_t>(mesh.indices.size());
  std::unordered_map<std::string_view, uint32_t, BytesHash> known;
  known.reserve(corners.size());
  for (const Vertex& corner : corners) {
    static_assert(std::has_unique_object_representations_v<uint16_t> &&
                  sizeof(Vertex) == 64);  // No padding.
    const std::string_view bytes(reinterpret_cast<const char*>(&corner),
                                 sizeof(Vertex));
    const auto [entry, is_new] =
        known.emplace(bytes, static_cast<uint32_t>(mesh.vertices.size()));
    if (is_new) mesh.vertices.push_back(corner);
    mesh.indices.push_back(entry->second);
  }
  Submesh submesh{.first_index = first,
                  .index_count = static_cast<uint32_t>(corners.size()),
                  .material_slot = material_slot};
  submesh.bounds = SubmeshBounds(mesh, submesh);
  mesh.submeshes.push_back(submesh);
}

}  // namespace

StatusOr<Mesh> BuildMesh(std::span<const SourceGeometry> parts) {
  Mesh mesh;
  for (const SourceGeometry& part : parts) {
    MO_RETURN_IF_ERROR(CheckGeometry(part));
    MO_ASSIGN_OR_RETURN(const std::vector<uint32_t> triangles,
                        TriangleList(part));
    if (triangles.empty()) continue;
    if (triangles.size() > kMaxMeshIndices - mesh.indices.size()) {
      return Status(StatusCode::kResourceExhausted, "the mesh is too large");
    }
    std::vector<Vertex> corners = MakeCorners(part, triangles);
    if (part.normals.empty()) AddFlatNormals(corners);
    if (part.normals.empty() || part.tangents.empty()) {
      if (!part.uv[0].empty() && HasUsableSize(corners) &&
          !HasCrowdedPoint(corners)) {
        MO_RETURN_IF_ERROR(AddTangents(corners));
      }
      // Also after MikkTSpace, which gives nothing useful where the texture
      // coordinates do not change.
      for (Vertex& corner : corners) {
        corner.tangent = FixTangent(corner.tangent, corner.normal) + 0.0f;
      }
    }
    AppendMerged(corners, part.material_slot, mesh);
  }
  return mesh;
}

}  // namespace moengine
