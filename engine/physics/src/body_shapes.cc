#include "body_shapes.h"

#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>

#include "moengine/assets/mesh.h"

namespace moengine {
namespace {

// After scaling, in meters. Jolt becomes inexact outside of this.
constexpr float kMinSize = 1e-3f;
constexpr float kMaxSize = 1e5f;

constexpr float kWeightlessDensity = 1e-6f;  // Instead of 1000.

StatusOr<ShapeRef> FromResult(const JPH::Shape::ShapeResult& result) {
  if (result.HasError()) {
    return Status(StatusCode::kInvalidArgument,
                  std::string(std::string_view(result.GetError())));
  }
  return ShapeRef(result.Get());
}

float Smallest(const Vec3& v) { return std::min({v.x, v.y, v.z}); }
float Largest(const Vec3& v) { return std::max({v.x, v.y, v.z}); }

struct CapsuleSize {
  float radius = 0;
  float height = 0;
};
CapsuleSize ScaledCapsule(const ColliderRecord& collider) {
  const Vec3 scale = glm::abs(collider.body_from_collider.scale);
  return {.radius = collider.size.x * std::max(scale.x, scale.z),
          .height = collider.size.y * scale.y};
}

bool IsInRange(float size) { return size >= kMinSize && size <= kMaxSize; }

}  // namespace

float CharacterPadding(const ColliderRecord& collider) {
  // Less than the distance at which Jolt reports contacts, 2 cm.
  return std::min(0.01f, 0.1f * ScaledCapsule(collider).radius);
}

float CapsuleRadius(const ColliderRecord& collider) {
  return ScaledCapsule(collider).radius;
}

StatusOr<ShapeRef> BodyShapes::Build(const ColliderRecord& collider,
                                     bool weightless) {
  MO_ASSIGN_OR_RETURN(ShapeRef shape, BuildUnplaced(collider, weightless));
  const Trs& place = collider.body_from_collider;
  const Quat rotation = glm::normalize(place.rotation);
  const Vec3 position =
      place.position + rotation * (place.scale * collider.offset);
  if (!IsFinite(position)) {
    return Status(StatusCode::kInvalidArgument, "its offset is too large");
  }
  if (position == Vec3(0) && rotation == glm::identity<Quat>()) return shape;
  return FromResult(JPH::RotatedTranslatedShapeSettings(ToJolt(position),
                                                        ToJolt(rotation), shape)
                        .Create());
}

StatusOr<ShapeRef> BodyShapes::BuildUnplaced(const ColliderRecord& collider,
                                             bool weightless) {
  const Vec3 scale = glm::abs(collider.body_from_collider.scale);
  const Status wrong_size(StatusCode::kInvalidArgument,
                          "its size must be from 1 mm to 100 km");
  JPH::Ref<JPH::ConvexShape> shape;
  switch (collider.kind) {
    case ColliderRecord::Kind::kBox: {
      const Vec3 size = collider.size * scale;
      if (!IsInRange(size.x) || !IsInRange(size.y) || !IsInRange(size.z)) {
        return wrong_size;
      }
      // Jolt rounds the edges by this much inside the box, which makes
      // collisions faster.
      const float edge =
          std::min(JPH::cDefaultConvexRadius, 0.1f * Smallest(size));
      shape = new JPH::BoxShape(ToJolt(size * 0.5f), edge);
      break;
    }
    case ColliderRecord::Kind::kSphere: {
      const float radius = collider.size.x * Largest(scale);
      if (!IsInRange(radius)) return wrong_size;
      shape = new JPH::SphereShape(radius);
      break;
    }
    case ColliderRecord::Kind::kCapsule: {
      auto [radius, height] = ScaledCapsule(collider);
      if (!IsInRange(radius) || !IsInRange(height)) return wrong_size;
      if (collider.is_character) {
        const float padding = CharacterPadding(collider);
        radius -= padding;
        height -= 2 * padding;
      }
      const float half_middle = height / 2 - radius;
      if (half_middle < kMinSize) {
        shape = new JPH::SphereShape(radius);
      } else {
        shape = new JPH::CapsuleShape(half_middle, radius);
      }
      break;
    }
    case ColliderRecord::Kind::kMesh:
    case ColliderRecord::Kind::kHull: {
      const StatusOr<ShapeRef>& mesh =
          FindMesh(collider.mesh, collider.kind == ColliderRecord::Kind::kHull,
                   weightless);
      if (!mesh.ok()) return mesh.status();
      const Vec3 signed_scale = collider.body_from_collider.scale;
      if (signed_scale == Vec3(1)) return *mesh;
      if (!IsInRange(scale.x) || !IsInRange(scale.y) || !IsInRange(scale.z)) {
        return wrong_size;
      }
      ShapeRef scaled(new JPH::ScaledShape(*mesh, ToJolt(signed_scale)));
      const Vec3 extent = FromJolt(scaled->GetLocalBounds().GetExtent());
      if (!(Largest(extent) <= kMaxSize)) return wrong_size;
      return scaled;
    }
  }
  if (weightless) shape->SetDensity(kWeightlessDensity);
  return ShapeRef(shape);
}

const StatusOr<ShapeRef>& BodyShapes::FindMesh(const AssetId& id, bool hull,
                                               bool weightless) {
  const MeshKey key(id, hull, weightless);
  const auto it = meshes_.find(key);
  if (it != meshes_.end()) return it->second;
  return meshes_.emplace(key, LoadMesh(id, hull, weightless)).first->second;
}

StatusOr<ShapeRef> BodyShapes::LoadMesh(const AssetId& id, bool hull,
                                        bool weightless) {
  if (id.is_nil()) {
    return Status(StatusCode::kInvalidArgument, "it has no mesh");
  }
  MO_ASSIGN_OR_RETURN(const std::string file, load_asset_(id));
  MO_ASSIGN_OR_RETURN(const Mesh mesh, DecodeMesh(file));
  for (const Vertex& vertex : mesh.vertices) {
    if (Largest(glm::abs(vertex.position)) > kMaxSize) {
      return Status(StatusCode::kInvalidArgument, "its mesh is too large");
    }
  }
  if (hull) {
    JPH::Array<JPH::Vec3> points;
    points.reserve(mesh.vertices.size());
    for (const Vertex& vertex : mesh.vertices) {
      points.push_back(ToJolt(vertex.position));
    }
    JPH::ConvexHullShapeSettings settings(points);
    if (weightless) settings.SetDensity(kWeightlessDensity);
    return FromResult(settings.Create());
  }
  JPH::VertexList vertices;
  vertices.reserve(mesh.vertices.size());
  for (const Vertex& vertex : mesh.vertices) {
    vertices.push_back(
        JPH::Float3(vertex.position.x, vertex.position.y, vertex.position.z));
  }
  JPH::IndexedTriangleList triangles;
  triangles.reserve(mesh.indices.size() / 3);
  for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
    triangles.push_back(JPH::IndexedTriangle(
        mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]));
  }
  return FromResult(
      JPH::MeshShapeSettings(std::move(vertices), std::move(triangles))
          .Create());
}

void BodyShapes::Forget(const AssetId& mesh) {
  std::erase_if(meshes_, [&](const auto& entry) {
    return std::get<AssetId>(entry.first) == mesh;
  });
}

StatusOr<ShapeRef> JoinShapes(std::span<const ShapeRef> shapes) {
  if (shapes.size() == 1) return shapes[0];
  JPH::StaticCompoundShapeSettings settings;
  for (const ShapeRef& shape : shapes) {
    settings.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), shape);
  }
  return FromResult(settings.Create());
}

}  // namespace moengine
