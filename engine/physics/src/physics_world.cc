#include "moengine/physics/physics_world.h"

#include "jolt.h"
//
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/BodyLockInterface.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollector.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/EmptyShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <map>
#include <optional>
#include <unordered_map>
#include <utility>

#include "body_shapes.h"
#include "character.h"
#include "collider_records.h"
#include "contacts.h"
#include "jolt_jobs.h"
#include "moengine/core/check.h"

namespace moengine {
namespace {

// ---- Layers ----------------------------------------------------------------

// Jolt's layer of a body has a bit for each of our layers that its colliders
// are in, and one that says whether it can move.
constexpr JPH::ObjectLayer kMovingBit = 1u << kMaxPhysicsLayers;
constexpr JPH::BroadPhaseLayer kStill(0);
constexpr JPH::BroadPhaseLayer kMoving(1);

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
 public:
  JPH::uint GetNumBroadPhaseLayers() const override { return 2; }
  JPH::BroadPhaseLayer GetBroadPhaseLayer(
      JPH::ObjectLayer layer) const override {
    return (layer & kMovingBit) != 0 ? kMoving : kStill;
  }
};

class BroadPhaseFilter final : public JPH::ObjectVsBroadPhaseLayerFilter {
 public:
  bool ShouldCollide(JPH::ObjectLayer layer,
                     JPH::BroadPhaseLayer other) const override {
    return (layer & kMovingBit) != 0 || other == kMoving;
  }
};

class PairFilter final : public JPH::ObjectLayerPairFilter {
 public:
  explicit PairFilter(const PhysicsLayers& layers) : layers_(layers) {}
  bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
    if (((a | b) & kMovingBit) == 0) return false;
    for (int i = 0; i < kMaxPhysicsLayers; ++i) {
      if ((a >> i & 1) == 0) continue;
      for (int j = 0; j < kMaxPhysicsLayers; ++j) {
        if ((b >> j & 1) != 0 && layers_.Collide(i, j)) return true;
      }
    }
    return false;
  }

 private:
  const PhysicsLayers& layers_;
};

// ---- Queries ---------------------------------------------------------------

class QueryLayerFilter final : public JPH::ObjectLayerFilter {
 public:
  explicit QueryLayerFilter(uint32_t layers) : layers_(layers) {}
  bool ShouldCollide(JPH::ObjectLayer layer) const override {
    return (layer & layers_ & (kMovingBit - 1)) != 0;
  }

 private:
  const uint32_t layers_;
};

// Passes on the hits that `options` ask for. `on_hit` gets the body, the
// collider and Jolt's result, and returns whether only closer hits matter from
// now on.
template <typename Base, typename OnHit>
class QueryCollector final : public Base {
 public:
  QueryCollector(const QueryOptions& options, OnHit on_hit)
      : options_(options), on_hit_(std::move(on_hit)) {}

  void OnBody(const JPH::Body& body) override { body_ = &body; }
  void AddHit(const Base::ResultType& result) override {
    if (Simulated(*body_).wanted.entity == options_.ignore) return;
    const ColliderRecord& collider = FindCollider(*body_, result.mSubShapeID2);
    if (collider.is_trigger && !options_.triggers) return;
    if ((options_.layers >> collider.layer & 1) == 0) return;
    const float fraction = result.GetEarlyOutFraction();
    // Jolt also reports hits that are not closer than the last one.
    if (on_hit_(*body_, collider, result) &&
        fraction < this->GetEarlyOutFraction()) {
      this->UpdateEarlyOutFraction(fraction);
    }
  }

 private:
  const QueryOptions& options_;
  OnHit on_hit_;
  const JPH::Body* body_ = nullptr;
};

constexpr float kMaxRayDistance = 1e6f;
// Jolt multiplies several distances with each other when it moves a sphere
// along triangles. Beyond this, the results may not fit in 32 bits.
constexpr float kMaxSphereCast = 1e4f;

// The whole way of a ray, or nothing if there is none.
std::optional<Vec3> PathOf(const Vec3& origin, const Vec3& direction,
                           float distance, float max_distance) {
  if (!IsFinite(origin) || !IsFinite(direction) || !(distance > 0)) return {};
  // First makes the largest component 1, because squares can overflow.
  const float largest = std::max(
      {std::abs(direction.x), std::abs(direction.y), std::abs(direction.z)});
  if (largest == 0) return {};
  return glm::normalize(direction / largest) * std::min(distance, max_distance);
}

// ---- Bodies ----------------------------------------------------------------

JPH::EMotionType MotionTypeOf(const RigidBody& settings) {
  switch (settings.type) {
    case BodyType::kStatic:
      return JPH::EMotionType::Static;
    case BodyType::kKinematic:
      return JPH::EMotionType::Kinematic;
    case BodyType::kDynamic:
      return JPH::EMotionType::Dynamic;
  }
  return JPH::EMotionType::Static;
}

JPH::EAllowedDOFs FreeAxes(const RigidBody& settings) {
  using Axes = JPH::EAllowedDOFs;
  uint32_t result = 0;
  const auto allow = [&](bool locked, Axes axis) {
    if (!locked) result |= static_cast<uint32_t>(axis);
  };
  allow(settings.lock_position.x, Axes::TranslationX);
  allow(settings.lock_position.y, Axes::TranslationY);
  allow(settings.lock_position.z, Axes::TranslationZ);
  allow(settings.lock_rotation.x, Axes::RotationX);
  allow(settings.lock_rotation.y, Axes::RotationY);
  allow(settings.lock_rotation.z, Axes::RotationZ);
  // Jolt means its values to be combined.
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  return static_cast<Axes>(result);
}

// Whether a body can change to `b` without being created again.
bool HasSameBuild(const BodyRecord& a, const BodyRecord& b) {
  RigidBody settings = a.settings;
  settings.linear_damping = b.settings.linear_damping;
  settings.angular_damping = b.settings.angular_damping;
  settings.gravity_scale = b.settings.gravity_scale;
  return settings == b.settings &&
         std::ranges::equal(a.colliders, b.colliders, HasSameShape);
}

// Makes the vector shorter if any number is larger than `limit`.
Vec3 Limit(const Vec3& v, float limit) {
  const float largest = std::max({std::abs(v.x), std::abs(v.y), std::abs(v.z)});
  return largest > limit ? v / largest * limit : v;
}

Status RequireFinite(const Vec3& v) {
  if (IsFinite(v)) return OkStatus();
  return Status(StatusCode::kInvalidArgument, "the numbers must be finite");
}

}  // namespace

// ---- PhysicsLayers ---------------------------------------------------------

PhysicsLayers::PhysicsLayers() {
  const Status status = Add("default");
  MO_CHECK(status.ok(), status.ToString());
}

Status PhysicsLayers::Add(std::string_view name) {
  if (name.empty()) {
    return Status(StatusCode::kInvalidArgument, "a layer needs a name");
  }
  if (Find(name).ok()) {
    return Status(StatusCode::kAlreadyExists,
                  std::format("there is already a layer \"{}\"", name));
  }
  if (names_.size() == static_cast<size_t>(kMaxPhysicsLayers)) {
    return Status(
        StatusCode::kResourceExhausted,
        std::format("there are at most {} layers", kMaxPhysicsLayers));
  }
  names_.emplace_back(name);
  const int added = static_cast<int>(names_.size()) - 1;
  for (int i = 0; i <= added; ++i) SetCollision(i, added, true);
  return OkStatus();
}

StatusOr<int> PhysicsLayers::Find(std::string_view name) const {
  const auto it = std::ranges::find(names_, name);
  if (it == names_.end()) {
    return Status(StatusCode::kNotFound,
                  std::format("there is no layer \"{}\"", name));
  }
  return static_cast<int>(it - names_.begin());
}

void PhysicsLayers::SetCollision(int a, int b, bool enabled) {
  MO_CHECK(a >= 0 && std::cmp_less(a, names_.size()) && b >= 0 &&
               std::cmp_less(b, names_.size()),
           "there is no such layer");
  const auto set = [&](int from, int to) {
    uint16_t& mask = masks_.at(static_cast<size_t>(from));
    const auto bit = static_cast<uint16_t>(1u << to);
    mask = static_cast<uint16_t>(enabled ? mask | bit : mask & ~bit);
  };
  set(a, b);
  set(b, a);
}

bool PhysicsLayers::Collide(int a, int b) const {
  return (masks_.at(static_cast<size_t>(a)) >> b & 1) != 0;
}

// ---- PhysicsWorld::Impl ----------------------------------------------------

class PhysicsWorld::Impl {
 public:
  Impl(Scene& scene, Options options)
      : scene_(scene),
        logger_(LoggerOf(options)),
        layers_(std::move(options.layers)),
        gravity_(options.gravity),
        shapes_(std::move(options.load_asset)),
        pair_filter_(layers_),
        contacts_(layers_) {
    if (options.jobs && options.jobs->worker_count() > 0) {
      jobs_ = std::make_unique<JoltJobs>(*options.jobs);
    } else {
      jobs_ =
          std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
    }
    system_.Init(options.max_bodies, /*inNumBodyMutexes=*/0,
                 /*inMaxBodyPairs=*/65'536, /*inMaxContactConstraints=*/16'384,
                 broad_phase_layers_, broad_phase_filter_, pair_filter_);
    system_.SetContactListener(&contacts_);
    system_.SetGravity(ToJolt(gravity_));
  }

  ~Impl() {
    for (const auto& body : bodies_) RemoveFromJolt(*body);
  }

  void Step(float delta) {
    MO_CHECK(delta > 0 && std::isfinite(delta), "time must go forward");
    Sync();
    motions_.clear();
    for (const auto& body : bodies_) {
      if (!body->character) MoveKinematic(*body, delta);
    }
    // Afterwards, so that they move with what they stand on.
    for (const auto& body : bodies_) {
      if (body->character) MoveCharacter(*body, delta);
    }
    const JPH::EPhysicsUpdateError error =
        system_.Update(delta, /*inCollisionSteps=*/1, &memory_, jobs_.get());
    if (error != JPH::EPhysicsUpdateError::None && !reported_overflow_) {
      reported_overflow_ = true;
      logger_.Warning("physics",
                      "too many bodies touch each other; some contacts are "
                      "ignored");
    }
    const bool scene_is_known = synced_version_ == scene_.version();
    for (const auto& body : bodies_) WriteBack(*body);
    // Our own changes are nothing new.
    if (scene_is_known) synced_version_ = scene_.version();
    contacts_.FinishStep([&](uint64_t serial) {
      const auto it = by_serial_.find(serial);
      return it != by_serial_.end() && !it->second->id.IsInvalid() &&
             !Bodies().IsActive(it->second->id);
    });
  }

  // Makes the bodies match the scene.
  void Sync() {
    if (synced_version_ == scene_.version()) return;
    synced_version_ = scene_.version();
    ++sync_;
    std::map<Entity, std::string> problems;
    const ReportProblem report = [&](Entity entity, std::string_view problem) {
      std::string& all = problems[entity];
      if (!all.empty()) all += "; ";
      all += problem;
    };
    std::vector<BodyRecord> added;
    for (BodyRecord& record : ReadBodies(scene_, layers_, report)) {
      const auto it = by_entity_.find(record.entity);
      if (it == by_entity_.end()) {
        added.push_back(std::move(record));
        continue;
      }
      it->second->last_seen = sync_;
      Update(*it->second, std::move(record));
    }
    std::erase_if(bodies_, [&](const std::unique_ptr<SimulatedBody>& body) {
      if (body->last_seen == sync_) return false;
      WakeNeighbors(*body);
      RemoveFromJolt(*body);
      by_entity_.erase(body->wanted.entity);
      by_serial_.erase(body->serial);
      build_problems_.erase(body->wanted.entity);
      return true;
    });
    // In the order in which the entities were created.
    std::ranges::sort(added, {}, &BodyRecord::entity);
    for (BodyRecord& record : added) {
      SimulatedBody& body =
          *bodies_.emplace_back(std::make_unique<SimulatedBody>());
      body.serial = next_serial_++;
      body.last_seen = sync_;
      body.wanted = std::move(record);
      by_entity_.emplace(body.wanted.entity, &body);
      by_serial_.emplace(body.serial, &body);
      Create(body, {});
    }
    // Adding bodies one by one makes finding them slow.
    constexpr size_t kMany = 100;
    if (added.size() >= kMany) system_.OptimizeBroadPhase();

    for (const auto& [entity, problem] : build_problems_) {
      report(entity, problem);
    }
    for (const auto& [entity, problem] : problems) {
      const auto it = reported_problems_.find(entity);
      if (it != reported_problems_.end() && it->second == problem) continue;
      logger_.Warning("physics", problem,
                      {{"entity", scene_.TryGet<Name>(entity)->name},
                       {"id", scene_.Id(entity).ToString()}});
    }
    reported_problems_ = std::move(problems);
  }

  // Null, with the reason, unless the entity has a dynamic body.
  StatusOr<JPH::BodyID> FindDynamic(Entity entity) {
    if (!scene_.IsAlive(entity)) {
      return Status(StatusCode::kNotFound, "the entity was destroyed");
    }
    Sync();
    const auto it = by_entity_.find(entity);
    if (it == by_entity_.end() || it->second->id.IsInvalid() ||
        Bodies().GetMotionType(it->second->id) != JPH::EMotionType::Dynamic) {
      return Status(StatusCode::kFailedPrecondition,
                    "the entity has no dynamic RigidBody that can move");
    }
    return it->second->id;
  }

  // Fails unless the entity is a character that can move.
  StatusOr<Character*> FindCharacter(Entity entity) {
    if (!scene_.IsAlive(entity)) {
      return Status(StatusCode::kNotFound, "the entity was destroyed");
    }
    Sync();
    const auto it = by_entity_.find(entity);
    if (it == by_entity_.end() || !it->second->character) {
      return Status(StatusCode::kFailedPrecondition,
                    "the entity has no CharacterController that can move");
    }
    FollowTeleport(*it->second);
    return it->second->character.get();
  }

  // Splits something that acts at a point into what moves the body and what
  // turns it. Jolt limits velocities, but computes with infinity if they change
  // too much at once, so this limits the change, far beyond anything useful.
  struct Push {
    JPH::Vec3 linear;
    JPH::Vec3 angular;
  };
  Push PushOf(JPH::BodyID id, const Vec3& vector,
              const std::optional<Vec3>& point) {
    constexpr float kMaxVector = 1e15f;
    constexpr float kMaxArm = 1e6f;
    const Vec3 linear = Limit(vector, kMaxVector);
    Vec3 angular(0);
    if (point) {
      const Vec3 center = FromJolt(Bodies().GetCenterOfMassPosition(id));
      angular = glm::cross(Limit(*point, kMaxArm) - center, linear);
    }
    return {.linear = LimitEffect(id, linear),
            .angular = LimitTurn(id, angular)};
  }
  JPH::Vec3 LimitEffect(JPH::BodyID id, const Vec3& linear) {
    const JPH::Body* const body =
        system_.GetBodyLockInterfaceNoLock().TryGetBody(id);
    MO_CHECK(body && body->IsDynamic(), "only dynamic bodies have a mass");
    const float inverse_mass =
        body->GetMotionProperties()->GetInverseMassUnchecked();
    return ToJolt(Limit(linear, kMaxChange / std::max(inverse_mass, 1e-6f)));
  }
  JPH::Vec3 LimitTurn(JPH::BodyID id, const Vec3& angular) {
    const Vec3 limited = Limit(angular, 1e21f);
    const Vec3 change = FromJolt(
        Bodies().GetInverseInertia(id).Multiply3x3(ToJolt(limited * 1e-6f)));
    const float largest =
        std::max({std::abs(change.x), std::abs(change.y), std::abs(change.z)});
    constexpr float kLimit = kMaxChange * 1e-6f;
    return ToJolt(largest > kLimit ? limited * (kLimit / largest) : limited);
  }

  template <typename OnHit>
  void CastRay(const Vec3& origin, const Vec3& path,
               const QueryOptions& options, OnHit on_hit) {
    Sync();
    QueryCollector<JPH::CastRayCollector, OnHit> collector(options,
                                                           std::move(on_hit));
    system_.GetNarrowPhaseQueryNoLock().CastRay(
        JPH::RRayCast(ToJolt(origin), ToJolt(path)), JPH::RayCastSettings(),
        collector, {}, QueryLayerFilter(options.layers));
  }

  template <typename OnHit>
  void CastSphere(const Vec3& origin, float radius, const Vec3& path,
                  const QueryOptions& options, OnHit on_hit) {
    Sync();
    QueryCollector<JPH::CastShapeCollector, OnHit> collector(options,
                                                             std::move(on_hit));
    const JPH::SphereShape sphere(radius);
    sphere.SetEmbedded();
    system_.GetNarrowPhaseQueryNoLock().CastShape(
        JPH::RShapeCast(&sphere, JPH::Vec3::sReplicate(1),
                        JPH::RMat44::sTranslation(ToJolt(origin)),
                        ToJolt(path)),
        JPH::ShapeCastSettings(), JPH::RVec3::sZero(), collector, {},
        QueryLayerFilter(options.layers));
  }

  std::vector<Entity> Overlap(const JPH::Shape& shape, const Vec3& center,
                              const Quat& rotation,
                              const QueryOptions& options) {
    Sync();
    std::vector<std::pair<uint64_t, Entity>> found;
    const auto on_hit = [&](const JPH::Body& body,
                            const ColliderRecord& collider,
                            const JPH::CollideShapeResult&) {
      found.emplace_back(Simulated(body).serial, collider.entity);
      return false;
    };
    QueryCollector<JPH::CollideShapeCollector, decltype(on_hit)> collector(
        options, on_hit);
    system_.GetNarrowPhaseQueryNoLock().CollideShape(
        &shape, JPH::Vec3::sReplicate(1),
        JPH::RMat44::sRotationTranslation(ToJolt(rotation), ToJolt(center)),
        JPH::CollideShapeSettings(), JPH::RVec3::sZero(), collector, {},
        QueryLayerFilter(options.layers));
    // By age of the body, so that the order is the same in each run.
    std::ranges::sort(found);
    const auto repeated = std::ranges::unique(found);
    found.erase(repeated.begin(), repeated.end());
    std::vector<Entity> result;
    result.reserve(found.size());
    for (const auto& [serial, entity] : found) result.push_back(entity);
    return result;
  }

  void SetGravity(const Vec3& gravity) {
    if (!IsFinite(gravity)) return;
    gravity_ = gravity;
    system_.SetGravity(ToJolt(gravity));
    WakeAll();
  }

  void SetLayerCollision(int a, int b, bool enabled) {
    if (layers_.Collide(a, b) == enabled) return;
    layers_.SetCollision(a, b, enabled);
    for (const auto& body : bodies_) {
      if (!body->id.IsInvalid()) Bodies().InvalidateContactCache(body->id);
    }
    WakeAll();
  }

  void ReloadMeshes(std::span<const AssetId> ids) {
    for (const AssetId& id : ids) shapes_.Forget(id);
    for (const auto& body : bodies_) {
      const bool affected = std::ranges::any_of(
          body->wanted.colliders, [&](const ColliderRecord& collider) {
            return !collider.mesh.is_nil() &&
                   std::ranges::find(ids, collider.mesh) != ids.end();
          });
      if (affected) CreateAgain(*body);
    }
    // To report problems, or that there are none any more.
    synced_version_.reset();
  }

  JPH::BodyInterface& Bodies() { return system_.GetBodyInterfaceNoLock(); }
  const ContactTracker& contacts() const { return contacts_; }
  std::span<const BodyMotion> motions() const { return motions_; }
  const PhysicsLayers& layers() const { return layers_; }
  const Vec3& gravity() const { return gravity_; }

 private:
  static constexpr float kMaxChange = 1e9f;

  struct Velocities {
    Vec3 linear = Vec3(0);
    Vec3 angular = Vec3(0);
  };

  void Update(SimulatedBody& body, BodyRecord wanted) {
    const Trs previous = body.wanted.pose;
    if (!HasSameBuild(body.wanted, wanted)) {
      // Kinematic bodies would otherwise jump instead of pushing.
      const Trs stepped = body.stepped_pose;
      const bool stays_kinematic =
          body.wanted.settings.type == BodyType::kKinematic &&
          wanted.settings.type == BodyType::kKinematic;
      body.wanted = std::move(wanted);
      CreateAgain(body);
      if (stays_kinematic) body.stepped_pose = stepped;
      return;
    }
    // Shapes that differ only by rounding stay as they were built.
    for (size_t i = 0; i < wanted.colliders.size(); ++i) {
      wanted.colliders[i].body_from_collider =
          body.wanted.colliders[i].body_from_collider;
    }
    for (ColliderRecord& collider : body.colliders) {
      const auto it = std::ranges::find_if(
          wanted.colliders, [&](const ColliderRecord& other) {
            return HasSameShape(collider, other);
          });
      if (it != wanted.colliders.end()) collider = *it;
    }
    const RigidBody before = body.wanted.settings;
    body.wanted = std::move(wanted);
    if (body.id.IsInvalid()) return;
    if (before != body.wanted.settings) ApplySettings(body);
    const Trs& pose = body.wanted.pose;
    if (pose.position != previous.position ||
        pose.rotation != previous.rotation) {
      WakeNeighbors(body);
      Bodies().SetPositionAndRotation(
          body.id, ToJolt(pose.position), ToJolt(glm::normalize(pose.rotation)),
          IsStill(body) ? JPH::EActivation::DontActivate
                        : JPH::EActivation::Activate);
      WakeNeighbors(body);
    }
  }

  void ApplySettings(const SimulatedBody& body) {
    JPH::Body* const jolt_body =
        system_.GetBodyLockInterfaceNoLock().TryGetBody(body.id);
    if (!jolt_body || jolt_body->IsStatic()) return;
    JPH::MotionProperties& motion = *jolt_body->GetMotionProperties();
    motion.SetLinearDamping(body.wanted.settings.linear_damping);
    motion.SetAngularDamping(body.wanted.settings.angular_damping);
    motion.SetGravityFactor(body.wanted.settings.gravity_scale);
    Bodies().ActivateBody(body.id);
  }

  void CreateAgain(SimulatedBody& body) {
    Velocities velocities;
    if (!body.id.IsInvalid() && !IsStill(body)) {
      velocities = {.linear = FromJolt(Bodies().GetLinearVelocity(body.id)),
                    .angular = FromJolt(Bodies().GetAngularVelocity(body.id))};
    }
    WakeNeighbors(body);
    RemoveFromJolt(body);
    Create(body, velocities);
    WakeNeighbors(body);
  }

  void Create(SimulatedBody& body, const Velocities& velocities) {
    const BodyRecord& wanted = body.wanted;
    build_problems_.erase(wanted.entity);
    body.stepped_pose = wanted.pose;
    body.is_moving = false;
    body.colliders.clear();
    const std::unique_ptr<Character> previous = std::move(body.character);
    Character::Options character = {.serial = body.serial, .pose = wanted.pose};
    std::vector<ShapeRef> parts;
    const bool only_triggers =
        std::ranges::all_of(wanted.colliders, &ColliderRecord::is_trigger);
    for (const ColliderRecord& collider : wanted.colliders) {
      StatusOr<ShapeRef> part =
          shapes_.Build(collider, collider.is_trigger && !only_triggers);
      if (!part.ok()) {
        AddBuildProblem(body,
                        "a collider is left out: " + part.status().message());
        continue;
      }
      if (collider.is_character) {
        character.shape = *part;
        character.padding = CharacterPadding(collider);
        character.radius = CapsuleRadius(collider);
        character.layer = kMovingBit | 1u << collider.layer;
        character.collider_layer = collider.layer;
      }
      parts.push_back(*std::move(part));
      body.colliders.push_back(collider);
    }
    const bool is_dynamic = wanted.settings.type == BodyType::kDynamic;
    ShapeRef shape;
    if (!parts.empty()) {
      const StatusOr<ShapeRef> joined = JoinShapes(parts);
      if (joined.ok()) {
        shape = *joined;
      } else {
        AddBuildProblem(
            body, "the colliders are left out: " + joined.status().message());
        body.colliders.clear();
      }
    }
    if (!shape) {
      // Without a shape, only dynamic bodies do anything: they fall.
      if (!is_dynamic) return;
      shape = new JPH::EmptyShape();
    }

    const JPH::EAllowedDOFs free_axes = FreeAxes(wanted.settings);
    const JPH::EMotionType motion =
        is_dynamic && free_axes == JPH::EAllowedDOFs::None
            ? JPH::EMotionType::Static
            : MotionTypeOf(wanted.settings);
    const bool is_still = motion == JPH::EMotionType::Static;
    JPH::ObjectLayer layer = is_still ? 0 : kMovingBit;
    for (const ColliderRecord& collider : body.colliders) {
      layer |= 1u << collider.layer;
    }
    JPH::BodyCreationSettings settings(
        shape, ToJolt(wanted.pose.position),
        ToJolt(glm::normalize(wanted.pose.rotation)), motion, layer);
    settings.mUserData = reinterpret_cast<uint64_t>(&body);
    settings.mLinearDamping = wanted.settings.linear_damping;
    settings.mAngularDamping = wanted.settings.angular_damping;
    settings.mGravityFactor = wanted.settings.gravity_scale;
    // Bodies would otherwise stumble over the edges between triangles.
    settings.mEnhancedInternalEdgeRemoval = true;
    // This joins contacts of different colliders, and then reports only one.
    settings.mUseManifoldReduction = body.colliders.size() <= 1;
    settings.mMassPropertiesOverride.mMass = wanted.settings.mass;
    settings.mOverrideMassProperties =
        JPH::EOverrideMassProperties::CalculateInertia;
    if (motion == JPH::EMotionType::Dynamic) {
      settings.mAllowedDOFs = free_axes;
      settings.mMotionQuality = wanted.settings.continuous
                                    ? JPH::EMotionQuality::LinearCast
                                    : JPH::EMotionQuality::Discrete;
    }
    if (motion == JPH::EMotionType::Kinematic) {
      // So that triggers notice walls, and the other way around. Jolt cannot
      // test two meshes against each other.
      settings.mCollideKinematicVsNonDynamic = std::ranges::none_of(
          body.colliders, [](const ColliderRecord& collider) {
            return collider.kind == ColliderRecord::Kind::kMesh;
          });
    }
    if (motion != JPH::EMotionType::Dynamic || body.colliders.empty()) {
      // Meshes and nothing have no inertia of their own.
      settings.mOverrideMassProperties =
          JPH::EOverrideMassProperties::MassAndInertiaProvided;
      settings.mMassPropertiesOverride.mInertia =
          JPH::Mat44::sScale(wanted.settings.mass);
    }
    body.id = Bodies().CreateAndAddBody(
        settings,
        is_still ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
    if (body.id.IsInvalid()) {
      body.colliders.clear();
      AddBuildProblem(body, "there are too many bodies; it has none");
      return;
    }
    if (!is_still) {
      // Not in the settings, which must not have more than the highest speed.
      // That of an earlier body can have a little more, because of rounding.
      Bodies().SetLinearVelocity(body.id, ToJolt(velocities.linear));
      Bodies().SetAngularVelocity(body.id, ToJolt(velocities.angular));
    }
    if (wanted.character && character.shape) {
      body.character =
          std::make_unique<Character>(system_, layers_, memory_, character);
      if (previous) body.character->ContinueFrom(*previous);
      body.must_look_around = true;
    }
  }

  void AddBuildProblem(const SimulatedBody& body, std::string_view problem) {
    std::string& all = build_problems_[body.wanted.entity];
    if (!all.empty()) all += "; ";
    all += problem;
  }

  void RemoveFromJolt(SimulatedBody& body) {
    if (body.id.IsInvalid()) return;
    Bodies().RemoveBody(body.id);
    Bodies().DestroyBody(body.id);
    body.id = JPH::BodyID();
  }

  bool IsStill(const SimulatedBody& body) {
    return Bodies().GetMotionType(body.id) == JPH::EMotionType::Static;
  }

  // Jolt lets sleeping bodies float if what they rest on goes away.
  void WakeNeighbors(const SimulatedBody& body) {
    if (body.id.IsInvalid()) return;
    JPH::AABox box =
        Bodies().GetTransformedShape(body.id).GetWorldSpaceBounds();
    box.ExpandBy(JPH::Vec3::sReplicate(0.1f));
    Bodies().ActivateBodiesInAABox(box, {}, {});
  }

  void WakeAll() {
    for (const auto& body : bodies_) {
      if (!body->id.IsInvalid() && !IsStill(*body)) {
        Bodies().ActivateBody(body->id);
      }
    }
  }

  // Characters that the game has put elsewhere do not push anything on the way.
  void FollowTeleport(SimulatedBody& body) {
    const Vec3& position = body.wanted.pose.position;
    if (!body.must_look_around && position == body.stepped_pose.position) {
      return;
    }
    body.must_look_around = false;
    body.stepped_pose.position = position;
    body.character->Teleport(body.id, position);
  }

  void MoveCharacter(SimulatedBody& body, float delta) {
    const std::optional<CharacterController>& settings = body.wanted.character;
    if (!settings) return;
    FollowTeleport(body);
    Trs& pose = body.wanted.pose;
    pose.position = body.character->Move(body.id, *settings, pose.rotation,
                                         gravity_, delta);
    MoveKinematic(body, delta);
  }

  void AddMotion(const SimulatedBody& body, const Trs& from, const Trs& to) {
    motions_.push_back({.entity = body.wanted.entity,
                        .from = {.position = from.position,
                                 .rotation = glm::normalize(from.rotation)},
                        .to = {.position = to.position,
                               .rotation = glm::normalize(to.rotation)}});
  }

  void MoveKinematic(SimulatedBody& body, float delta) {
    if (body.wanted.settings.type != BodyType::kKinematic ||
        body.id.IsInvalid()) {
      return;
    }
    const Trs& target = body.wanted.pose;
    const bool moves = target.position != body.stepped_pose.position ||
                       target.rotation != body.stepped_pose.rotation;
    // One more time after the last movement, to stop it.
    if (!moves && !body.is_moving) return;
    const JPH::Quat rotation = ToJolt(glm::normalize(target.rotation));
    // Queries already see it at the target. Go back, so that it has a velocity
    // and pushes what is in the way.
    Bodies().SetPositionAndRotation(
        body.id, ToJolt(body.stepped_pose.position),
        ToJolt(glm::normalize(body.stepped_pose.rotation)),
        JPH::EActivation::Activate);
    Bodies().MoveKinematic(body.id, ToJolt(target.position), rotation, delta);
    if (moves) AddMotion(body, body.stepped_pose, target);
    body.stepped_pose = target;
    body.is_moving = moves;
  }

  void WriteBack(SimulatedBody& body) {
    if (body.character) {
      const Vec3& position = body.wanted.pose.position;
      const Entity entity = body.wanted.entity;
      if (scene_.TryGet<Transform>(entity)->position == position) return;
      scene_.Edit<Transform>(
          entity, [&](Transform& transform) { transform.position = position; });
      return;
    }
    if (body.id.IsInvalid() ||
        Bodies().GetMotionType(body.id) != JPH::EMotionType::Dynamic) {
      return;
    }
    JPH::RVec3 position;
    JPH::Quat rotation;
    Bodies().GetPositionAndRotation(body.id, position, rotation);
    Trs& pose = body.wanted.pose;
    const Vec3 new_position = FromJolt(position);
    const Quat new_rotation = FromJolt(rotation);
    if (!IsFinite(new_position) || !std::isfinite(glm::length(new_rotation))) {
      // Something extreme happened, such as a huge force. Start again from the
      // last valid position.
      Bodies().SetPositionRotationAndVelocity(
          body.id, ToJolt(pose.position), ToJolt(glm::normalize(pose.rotation)),
          JPH::Vec3::sZero(), JPH::Vec3::sZero());
      return;
    }
    if (pose.position == new_position && pose.rotation == new_rotation) return;
    AddMotion(body, pose, {.position = new_position, .rotation = new_rotation});
    pose.position = new_position;
    pose.rotation = new_rotation;
    scene_.Edit<Transform>(body.wanted.entity, [&](Transform& transform) {
      transform.position = new_position;
      transform.rotation = new_rotation;
    });
  }

  static Logger& LoggerOf(const Options& options) {
    MO_CHECK(options.logger, "a logger is required");
    MO_CHECK(options.load_asset, "an asset loader is required");
    return *options.logger;
  }

  // Runs before the members that need it are created.
  struct JoltIsReady {
    JoltIsReady() { InitializeJolt(); }
  };
  const JoltIsReady jolt_is_ready_;

  Scene& scene_;
  Logger& logger_;
  PhysicsLayers layers_;
  Vec3 gravity_;
  BodyShapes shapes_;

  const BroadPhaseLayers broad_phase_layers_;
  const BroadPhaseFilter broad_phase_filter_;
  const PairFilter pair_filter_;
  ContactTracker contacts_;
  // Uses the heap if a step needs more than this.
  JPH::TempAllocatorImplWithMallocFallback memory_{10 << 20};
  std::unique_ptr<JPH::JobSystem> jobs_;
  JPH::PhysicsSystem system_;

  std::vector<std::unique_ptr<SimulatedBody>> bodies_;  // By serial number.
  std::unordered_map<Entity, SimulatedBody*> by_entity_;
  std::unordered_map<uint64_t, SimulatedBody*> by_serial_;
  uint64_t next_serial_ = 0;
  std::vector<BodyMotion> motions_;
  std::optional<uint64_t> synced_version_;  // Of the scene.
  uint64_t sync_ = 0;

  std::map<Entity, std::string> build_problems_;  // Until it is built again.
  std::map<Entity, std::string> reported_problems_;
  bool reported_overflow_ = false;
};

// ---- PhysicsWorld ----------------------------------------------------------

PhysicsWorld::PhysicsWorld(Scene& scene, Options options)
    : impl_(std::make_unique<Impl>(scene, std::move(options))) {}

PhysicsWorld::~PhysicsWorld() = default;

void PhysicsWorld::Step(float delta) { impl_->Step(delta); }

std::span<const ContactEvent> PhysicsWorld::events() const {
  return impl_->contacts().events();
}

std::span<const BodyMotion> PhysicsWorld::motions() const {
  return impl_->motions();
}

StatusOr<Vec3> PhysicsWorld::Velocity(Entity entity) {
  if (const StatusOr<Character*> character = impl_->FindCharacter(entity);
      character.ok()) {
    return (*character)->velocity();
  }
  MO_ASSIGN_OR_RETURN(const JPH::BodyID id, impl_->FindDynamic(entity));
  return FromJolt(impl_->Bodies().GetLinearVelocity(id));
}

StatusOr<Vec3> PhysicsWorld::AngularVelocity(Entity entity) {
  MO_ASSIGN_OR_RETURN(const JPH::BodyID id, impl_->FindDynamic(entity));
  return FromJolt(impl_->Bodies().GetAngularVelocity(id));
}

Status PhysicsWorld::SetVelocity(Entity entity, const Vec3& velocity) {
  MO_RETURN_IF_ERROR(RequireFinite(velocity));
  MO_ASSIGN_OR_RETURN(const JPH::BodyID id, impl_->FindDynamic(entity));
  impl_->Bodies().ActivateBody(id);
  impl_->Bodies().SetLinearVelocity(id, ToJolt(Limit(velocity, 1e9f)));
  return OkStatus();
}

Status PhysicsWorld::SetAngularVelocity(Entity entity, const Vec3& velocity) {
  MO_RETURN_IF_ERROR(RequireFinite(velocity));
  MO_ASSIGN_OR_RETURN(const JPH::BodyID id, impl_->FindDynamic(entity));
  impl_->Bodies().ActivateBody(id);
  impl_->Bodies().SetAngularVelocity(id, ToJolt(Limit(velocity, 1e9f)));
  return OkStatus();
}

Status PhysicsWorld::AddForce(Entity entity, const Vec3& newtons,
                              const std::optional<Vec3>& point) {
  MO_RETURN_IF_ERROR(RequireFinite(newtons));
  if (point) MO_RETURN_IF_ERROR(RequireFinite(*point));
  MO_ASSIGN_OR_RETURN(const JPH::BodyID id, impl_->FindDynamic(entity));
  const auto [force, torque] = impl_->PushOf(id, newtons, point);
  impl_->Bodies().AddForceAndTorque(id, force, torque);
  return OkStatus();
}

Status PhysicsWorld::AddTorque(Entity entity, const Vec3& newton_meters) {
  MO_RETURN_IF_ERROR(RequireFinite(newton_meters));
  MO_ASSIGN_OR_RETURN(const JPH::BodyID id, impl_->FindDynamic(entity));
  impl_->Bodies().AddTorque(id, impl_->LimitTurn(id, newton_meters));
  return OkStatus();
}

Status PhysicsWorld::AddImpulse(Entity entity, const Vec3& newton_seconds,
                                const std::optional<Vec3>& point) {
  MO_RETURN_IF_ERROR(RequireFinite(newton_seconds));
  if (point) MO_RETURN_IF_ERROR(RequireFinite(*point));
  MO_ASSIGN_OR_RETURN(const JPH::BodyID id, impl_->FindDynamic(entity));
  const auto [linear, angular] = impl_->PushOf(id, newton_seconds, point);
  impl_->Bodies().AddImpulse(id, linear);
  impl_->Bodies().AddAngularImpulse(id, angular);
  return OkStatus();
}

Status PhysicsWorld::Wake(Entity entity) {
  MO_ASSIGN_OR_RETURN(const JPH::BodyID id, impl_->FindDynamic(entity));
  impl_->Bodies().ActivateBody(id);
  return OkStatus();
}

Status PhysicsWorld::Sleep(Entity entity) {
  MO_ASSIGN_OR_RETURN(const JPH::BodyID id, impl_->FindDynamic(entity));
  impl_->Bodies().DeactivateBody(id);
  return OkStatus();
}

StatusOr<bool> PhysicsWorld::IsAsleep(Entity entity) {
  MO_ASSIGN_OR_RETURN(const JPH::BodyID id, impl_->FindDynamic(entity));
  return !impl_->Bodies().IsActive(id);
}

Status PhysicsWorld::MoveCharacter(Entity entity, const Vec3& velocity) {
  MO_RETURN_IF_ERROR(RequireFinite(velocity));
  MO_ASSIGN_OR_RETURN(Character* const character, impl_->FindCharacter(entity));
  character->set_velocity(Limit(velocity, 500));
  return OkStatus();
}

StatusOr<bool> PhysicsWorld::IsGrounded(Entity entity) {
  MO_ASSIGN_OR_RETURN(const Character* const character,
                      impl_->FindCharacter(entity));
  return character->GroundNormal().has_value();
}

StatusOr<std::optional<Vec3>> PhysicsWorld::GroundNormal(Entity entity) {
  MO_ASSIGN_OR_RETURN(const Character* const character,
                      impl_->FindCharacter(entity));
  return character->GroundNormal();
}

namespace {

QueryHit HitOf(const Vec3& origin, const Vec3& path, const JPH::Body& body,
               const ColliderRecord& collider,
               const JPH::RayCastResult& result) {
  const Vec3 point = origin + path * result.mFraction;
  return {.collider = collider.entity,
          .body = Simulated(body).wanted.entity,
          .point = point,
          // A ray that starts inside has not crossed any surface.
          .normal = result.mFraction > 0
                        ? FromJolt(body.GetWorldSpaceSurfaceNormal(
                              result.mSubShapeID2, ToJolt(point)))
                        : -glm::normalize(path),
          .distance = glm::length(path) * result.mFraction};
}

}  // namespace

std::optional<QueryHit> PhysicsWorld::Raycast(const Vec3& origin,
                                              const Vec3& direction,
                                              float distance,
                                              const QueryOptions& options) {
  const std::optional<Vec3> path =
      PathOf(origin, direction, distance, kMaxRayDistance);
  if (!path) return {};
  std::optional<QueryHit> closest;
  impl_->CastRay(origin, *path, options,
                 [&](const JPH::Body& body, const ColliderRecord& collider,
                     const JPH::RayCastResult& result) {
                   const QueryHit hit =
                       HitOf(origin, *path, body, collider, result);
                   if (!closest || hit.distance < closest->distance) {
                     closest = hit;
                   }
                   return true;
                 });
  return closest;
}

std::vector<QueryHit> PhysicsWorld::RaycastAll(const Vec3& origin,
                                               const Vec3& direction,
                                               float distance,
                                               const QueryOptions& options) {
  const std::optional<Vec3> path =
      PathOf(origin, direction, distance, kMaxRayDistance);
  if (!path) return {};
  // By collider, because a mesh can be hit many times.
  std::map<std::pair<uint64_t, Entity>, QueryHit> closest;
  impl_->CastRay(origin, *path, options,
                 [&](const JPH::Body& body, const ColliderRecord& collider,
                     const JPH::RayCastResult& result) {
                   const QueryHit hit =
                       HitOf(origin, *path, body, collider, result);
                   const auto [it, is_new] = closest.try_emplace(
                       {Simulated(body).serial, collider.entity}, hit);
                   if (!is_new && hit.distance < it->second.distance) {
                     it->second = hit;
                   }
                   return false;
                 });
  std::vector<QueryHit> hits;
  hits.reserve(closest.size());
  for (const auto& [key, hit] : closest) hits.push_back(hit);
  std::ranges::stable_sort(hits, {}, &QueryHit::distance);
  return hits;
}

std::optional<QueryHit> PhysicsWorld::SphereCast(const Vec3& origin,
                                                 float radius,
                                                 const Vec3& direction,
                                                 float distance,
                                                 const QueryOptions& options) {
  const std::optional<Vec3> path =
      PathOf(origin, direction, distance, kMaxSphereCast);
  if (!path || !(radius > 0) || !std::isfinite(radius)) return {};
  std::optional<QueryHit> closest;
  impl_->CastSphere(
      origin, std::min(radius, kMaxSphereCast), *path, options,
      [&](const JPH::Body& body, const ColliderRecord& collider,
          const JPH::ShapeCastResult& result) {
        const float way = glm::length(*path) * result.mFraction;
        if (!closest || way < closest->distance) {
          const JPH::Vec3 back = ToJolt(-glm::normalize(*path));
          closest = {
              .collider = collider.entity,
              .body = Simulated(body).wanted.entity,
              .point = FromJolt(result.mContactPointOn2),
              .normal = FromJolt((-result.mPenetrationAxis).NormalizedOr(back)),
              .distance = way};
        }
        return true;
      });
  return closest;
}

std::vector<Entity> PhysicsWorld::OverlapBox(const Vec3& center,
                                             const Vec3& size,
                                             const Quat& rotation,
                                             const QueryOptions& options) {
  const float length = glm::length(rotation);
  if (!IsFinite(center) || !IsFinite(size) || !(length > 0) ||
      !std::isfinite(length) || !(size.x > 0 && size.y > 0 && size.z > 0)) {
    return {};
  }
  const JPH::BoxShape box(ToJolt(size * 0.5f), /*inConvexRadius=*/0);
  box.SetEmbedded();
  return impl_->Overlap(box, center, rotation / length, options);
}

std::vector<Entity> PhysicsWorld::OverlapSphere(const Vec3& center,
                                                float radius,
                                                const QueryOptions& options) {
  if (!IsFinite(center) || !(radius > 0) || !std::isfinite(radius)) return {};
  const JPH::SphereShape sphere(radius);
  sphere.SetEmbedded();
  return impl_->Overlap(sphere, center, glm::identity<Quat>(), options);
}

const Vec3& PhysicsWorld::gravity() const { return impl_->gravity(); }
void PhysicsWorld::SetGravity(const Vec3& gravity) {
  impl_->SetGravity(gravity);
}
const PhysicsLayers& PhysicsWorld::layers() const { return impl_->layers(); }
void PhysicsWorld::SetLayerCollision(int a, int b, bool enabled) {
  impl_->SetLayerCollision(a, b, enabled);
}
void PhysicsWorld::ReloadMeshes(std::span<const AssetId> ids) {
  impl_->ReloadMeshes(ids);
}

}  // namespace moengine
