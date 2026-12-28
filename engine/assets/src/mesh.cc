#include "moengine/assets/mesh.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <span>
#include <type_traits>

#include "moengine/assets/binary.h"
#include "moengine/assets/cooked_file.h"
#include "moengine/core/check.h"

namespace moengine {
namespace {

constexpr uint32_t kVersion = 1;

// Vertices are stored as a list of streams, so that further ones, such as the
// joints for skeletal animation, can be added.
constexpr uint32_t kBaseStream = 1;

static_assert(std::endian::native == std::endian::little);
static_assert(sizeof(Vertex) == 64 && std::is_trivially_copyable_v<Vertex>);

template <typename T>
std::string_view BytesOf(const std::vector<T>& values) {
  return {reinterpret_cast<const char*>(values.data()),
          values.size() * sizeof(T)};
}

template <typename T>
std::vector<T> ReadList(BinaryReader& reader, size_t count) {
  const std::string_view bytes = reader.Bytes(uint64_t{count} * sizeof(T));
  std::vector<T> values(bytes.size() / sizeof(T));
  if (!bytes.empty()) std::memcpy(values.data(), bytes.data(), bytes.size());
  return values;
}

Status CheckMesh(const Mesh& mesh) {
  const auto invalid = [](const std::string& message) {
    return Status(StatusCode::kDataLoss, "invalid mesh: " + message);
  };
  for (const Vertex& vertex : mesh.vertices) {
    const Vec3& p = vertex.position;
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
      return invalid("a position is not finite");
    }
  }
  for (const uint32_t index : mesh.indices) {
    if (index >= mesh.vertices.size()) {
      return invalid(std::format("there is no vertex {}", index));
    }
  }
  for (const Submesh& submesh : mesh.submeshes) {
    if (submesh.index_count == 0 || submesh.index_count % 3 != 0 ||
        uint64_t{submesh.first_index} + submesh.index_count >
            mesh.indices.size()) {
      return invalid("a submesh has a wrong range");
    }
    if (submesh.material_slot >= kMaxMaterialSlots) {
      return invalid("too many materials");
    }
  }
  return OkStatus();
}

}  // namespace

Aabb SubmeshBounds(const Mesh& mesh, const Submesh& submesh) {
  Aabb bounds;
  for (const uint32_t index :
       std::span(mesh.indices)
           .subspan(submesh.first_index, submesh.index_count)) {
    bounds.Include(mesh.vertices[index].position);
  }
  return bounds;
}

std::string EncodeMesh(const Mesh& mesh) {
  const Status status = CheckMesh(mesh);
  MO_CHECK(status.ok(), status.ToString());
  BinaryWriter writer;
  writer.U64(mesh.vertices.size());
  writer.U32(1);  // The number of streams.
  writer.U32(kBaseStream);
  writer.Bytes(BytesOf(mesh.vertices));
  writer.U64(mesh.indices.size());
  writer.Bytes(BytesOf(mesh.indices));
  writer.U64(mesh.submeshes.size());
  for (const Submesh& submesh : mesh.submeshes) {
    writer.U32(submesh.first_index);
    writer.U32(submesh.index_count);
    writer.U32(submesh.material_slot);
  }
  return EncodeCookedFile(AssetType::kMesh, kVersion, writer.data());
}

StatusOr<Mesh> DecodeMesh(std::string_view file) {
  MO_ASSIGN_OR_RETURN(const std::string_view payload,
                      DecodeCookedFile(file, AssetType::kMesh, kVersion));
  BinaryReader reader(payload);
  Mesh mesh;
  const size_t vertex_count = reader.Count(sizeof(Vertex));
  const uint32_t stream_count = reader.U32();
  const uint32_t stream = reader.U32();
  MO_RETURN_IF_ERROR(reader.status());
  if (stream_count != 1 || stream != kBaseStream) {
    return Status(StatusCode::kDataLoss, "invalid mesh: unknown vertex data");
  }
  mesh.vertices = ReadList<Vertex>(reader, vertex_count);
  mesh.indices = ReadList<uint32_t>(reader, reader.Count(sizeof(uint32_t)));
  mesh.submeshes.resize(reader.Count(3 * sizeof(uint32_t)));
  for (Submesh& submesh : mesh.submeshes) {
    submesh.first_index = reader.U32();
    submesh.index_count = reader.U32();
    submesh.material_slot = reader.U32();
  }
  MO_RETURN_IF_ERROR(reader.Finish());
  MO_RETURN_IF_ERROR(CheckMesh(mesh));
  for (Submesh& submesh : mesh.submeshes) {
    submesh.bounds = SubmeshBounds(mesh, submesh);
  }
  return mesh;
}

}  // namespace moengine
