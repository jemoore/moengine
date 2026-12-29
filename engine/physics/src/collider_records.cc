#include "collider_records.h"

#include <cstddef>
#include <format>
#include <optional>
#include <unordered_map>
#include <utility>

namespace moengine {
namespace {

// Beyond this, 32 bits no longer resolve half a meter.
constexpr float kMaxPosition = 1e6f;

bool IsNear(const Vec3& a, const Vec3& b) {
  constexpr float kTolerance = 1e-4f;
  return glm::all(
      glm::lessThanEqual(glm::abs(a - b), kTolerance * (1.0f + glm::abs(a))));
}

bool IsNear(const Quat& a, const Quat& b) {
  constexpr float kTolerance = 1e-5f;
  return std::abs(glm::dot(a, b)) >= 1 - kTolerance;
}

bool IsValidPose(const Trs& pose) {
  const float length = glm::dot(pose.rotation, pose.rotation);
  // Written so that NaN is not valid.
  return glm::all(
             glm::lessThanEqual(glm::abs(pose.position), Vec3(kMaxPosition))) &&
         length > 1e-6f && length < 1e6f;
}

class Reader {
 public:
  Reader(const Scene& scene, const PhysicsLayers& layers,
         const ReportProblem& report)
      : scene_(scene), layers_(layers), report_(report) {}

  std::vector<BodyRecord> Read() {
    scene_.ForEach<CharacterController>(
        [&](Entity entity, const CharacterController& character) {
          AddCharacter(entity, character);
        });
    scene_.ForEach<RigidBody>([&](Entity entity, const RigidBody& settings) {
      if (scene_.TryGet<CharacterController>(entity)) {
        report_(entity, "a character does not use its RigidBody");
        return;
      }
      if (settings.type == BodyType::kDynamic &&
          scene_.Parent(entity) != kNullEntity) {
        report_(entity,
                "a dynamic body must be a root entity; it does not move");
        RigidBody stays = settings;
        stays.type = BodyType::kStatic;
        AddBody(entity, stays);
        return;
      }
      AddBody(entity, settings);
    });
    scene_.ForEach<BoxCollider>([&](Entity entity, const BoxCollider& box) {
      Add(entity, box, {.kind = Kind::kBox, .size = box.size});
    });
    scene_.ForEach<SphereCollider>([&](Entity entity,
                                       const SphereCollider& sphere) {
      Add(entity, sphere, {.kind = Kind::kSphere, .size = Vec3(sphere.radius)});
    });
    scene_.ForEach<CapsuleCollider>(
        [&](Entity entity, const CapsuleCollider& capsule) {
          Add(entity, capsule,
              {.kind = Kind::kCapsule,
               .size = {capsule.radius, capsule.height, 0}});
        });
    scene_.ForEach<MeshCollider>([&](Entity entity, const MeshCollider& mesh) {
      Add(entity, mesh,
          {.kind = mesh.convex ? Kind::kHull : Kind::kMesh,
           .mesh = mesh.mesh.id});
    });
    return std::move(bodies_);
  }

 private:
  using Kind = ColliderRecord::Kind;
  static constexpr size_t kNone = ~size_t{0};

  // Returns its index, or kNone.
  size_t AddBody(Entity entity, const RigidBody& settings) {
    size_t& index = indices_.emplace(entity, kNone).first->second;
    const std::optional<Trs> pose = PoseOf(entity);
    if (!pose || !IsValidPose(*pose)) {
      report_(entity,
              pose ? "it is too far away, or its position or rotation is "
                     "invalid; it has no body"
                   : "its scale is zero or skewed; it has no body");
      return kNone;
    }
    index = bodies_.size();
    bodies_.push_back({.entity = entity, .settings = settings, .pose = *pose});
    scales_.push_back(pose->scale);
    return index;
  }

  void AddCharacter(Entity entity, const CharacterController& character) {
    const bool can_move = scene_.Parent(entity) == kNullEntity;
    if (!can_move) {
      report_(entity, "a character must be a root entity; it does not move");
    }
    const size_t index = AddBody(
        entity, {.type = can_move ? BodyType::kKinematic : BodyType::kStatic});
    if (index == kNone) return;
    if (can_move) bodies_[index].character = character;
    // The same fields as those of any collider.
    const CapsuleCollider capsule = {.offset = character.offset,
                                     .layer = character.layer};
    Add(entity, capsule,
        {.kind = Kind::kCapsule,
         .size = {character.radius, character.height, 0},
         .is_character = can_move});
  }

  std::optional<Trs> PoseOf(Entity entity) const {
    // Exact for roots, so that a change by the game can be told from what
    // physics wrote.
    if (scene_.Parent(entity) == kNullEntity) {
      const Transform& transform = *scene_.TryGet<Transform>(entity);
      return Trs{.position = transform.position,
                 .rotation = transform.rotation,
                 .scale = transform.scale};
    }
    return DecomposeTrs(scene_.WorldMatrix(entity));
  }

  // The body that a collider on `entity` belongs to.
  size_t FindBody(Entity entity) {
    for (Entity e = entity; e != kNullEntity; e = scene_.Parent(e)) {
      if (scene_.TryGet<RigidBody>(e) ||
          scene_.TryGet<CharacterController>(e)) {
        return indices_.at(e);
      }
    }
    if (const auto it = indices_.find(entity); it != indices_.end()) {
      return it->second;
    }
    return AddBody(entity, {.type = BodyType::kStatic});
  }

  template <typename Collider>
  void Add(Entity entity, const Collider& collider, ColliderRecord record) {
    const size_t index = FindBody(entity);
    if (index == kNone) return;
    BodyRecord& body = bodies_[index];
    // Without the position of the body, so that rounding does not make the
    // shape differ each time that it moves.
    record.body_from_collider = {.scale = scales_[index]};
    if (entity != body.entity) {
      Mat4 matrix(1);
      for (Entity e = entity; e != body.entity; e = scene_.Parent(e)) {
        const Transform& transform = *scene_.TryGet<Transform>(e);
        matrix = ComposeTrs({.position = transform.position,
                             .rotation = transform.rotation,
                             .scale = transform.scale}) *
                 matrix;
      }
      const std::optional<Trs> place =
          DecomposeTrs(ComposeTrs({.scale = scales_[index]}) * matrix);
      if (!place || !IsValidPose(*place)) {
        report_(entity,
                "its scale is zero or skewed, or its position is invalid; its "
                "collider is left out");
        return;
      }
      record.body_from_collider = *place;
    }
    record.entity = entity;
    record.offset = collider.offset;
    record.friction = collider.friction;
    record.restitution = collider.restitution;
    record.is_trigger = collider.is_trigger;
    if (const StatusOr<int> layer = layers_.Find(collider.layer); layer.ok()) {
      record.layer = *layer;
    } else {
      report_(entity, std::format("there is no layer \"{}\"; it uses the first",
                                  collider.layer));
    }
    if (record.kind == Kind::kMesh &&
        body.settings.type == BodyType::kDynamic) {
      report_(entity,
              "the mesh collider of a dynamic body must be convex; it uses a "
              "convex shape");
      record.kind = Kind::kHull;
    }
    body.colliders.push_back(record);
  }

  const Scene& scene_;
  const PhysicsLayers& layers_;
  const ReportProblem& report_;
  std::vector<BodyRecord> bodies_;
  std::vector<Vec3> scales_;  // Of `bodies_`.
  std::unordered_map<Entity, size_t> indices_;
};

}  // namespace

bool HasSameShape(const ColliderRecord& a, const ColliderRecord& b) {
  return a.entity == b.entity && a.kind == b.kind && a.size == b.size &&
         a.mesh == b.mesh && a.offset == b.offset &&
         IsNear(a.body_from_collider.position, b.body_from_collider.position) &&
         IsNear(a.body_from_collider.rotation, b.body_from_collider.rotation) &&
         IsNear(a.body_from_collider.scale, b.body_from_collider.scale) &&
         a.layer == b.layer && a.is_trigger == b.is_trigger &&
         a.is_character == b.is_character;
}

std::vector<BodyRecord> ReadBodies(const Scene& scene,
                                   const PhysicsLayers& layers,
                                   const ReportProblem& report) {
  return Reader(scene, layers, report).Read();
}

}  // namespace moengine
