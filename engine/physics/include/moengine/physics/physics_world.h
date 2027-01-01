// Simulates the rigid bodies of a scene.

#ifndef MOENGINE_PHYSICS_PHYSICS_WORLD_H_
#define MOENGINE_PHYSICS_PHYSICS_WORLD_H_

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/job_system.h"
#include "moengine/core/log.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/reflect/references.h"
#include "moengine/scene/scene.h"

namespace moengine {

inline constexpr int kMaxPhysicsLayers = 16;

// Which colliders can touch each other.
class PhysicsLayers {
 public:
  // Only the layer "default".
  PhysicsLayers();

  // Adds a layer that collides with all. Fails if the name is empty or taken,
  // or if there are already kMaxPhysicsLayers.
  Status Add(std::string_view name);
  // Fails if there is no such layer.
  StatusOr<int> Find(std::string_view name) const;
  // Applies in both directions. The layers must exist.
  void SetCollision(int a, int b, bool enabled);
  bool Collide(int a, int b) const;
  std::span<const std::string> names() const { return names_; }

 private:
  std::vector<std::string> names_;
  std::array<uint16_t, kMaxPhysicsLayers> masks_ = {};  // One bit per layer.
};

// Two colliders started or stopped touching.
struct ContactEvent {
  enum class Kind { kEnter, kExit };
  Kind kind = Kind::kEnter;
  // At least one of the colliders is a trigger, so nothing was stopped.
  bool is_trigger = false;
  // The entities with the colliders, and those with the RigidBody, or again the
  // collider if there is none. May no longer be alive for kExit.
  Entity collider_a = kNullEntity;
  Entity collider_b = kNullEntity;
  Entity body_a = kNullEntity;
  Entity body_b = kNullEntity;
  // Only for kEnter, in world space.
  Vec3 point = Vec3(0);
  Vec3 normal = Vec3(0);  // From a to b.
  float speed = 0;        // How fast they approached each other.
};

// How the last step moved a body. In world space, and always without scale.
struct BodyMotion {
  Entity entity = kNullEntity;
  Trs from;
  Trs to;
};

struct QueryOptions {
  uint32_t layers = 0xffff;     // One bit for each layer to include.
  bool triggers = false;        // Whether to include them.
  Entity ignore = kNullEntity;  // A body, or a collider without one.
};

struct QueryHit {
  Entity collider = kNullEntity;
  Entity body = kNullEntity;  // As in ContactEvent.
  Vec3 point = Vec3(0);
  Vec3 normal = Vec3(0);  // Points away from the surface.
  float distance = 0;     // How far the ray or sphere got.
};

// Bodies follow the components of the scene. Changes to them take effect with
// the next call of Step or any query.
//
// The same scene and the same calls give the same result, however many threads
// `jobs` has. Not thread-safe.
class PhysicsWorld {
 public:
  // Returns the cooked file of a mesh.
  using AssetLoader = std::function<StatusOr<std::string>(const AssetId&)>;

  struct Options {
    // Receives messages. Must outlive the world.
    Logger* logger = nullptr;
    // Must outlive the world. Null to do all work on the calling thread.
    JobSystem* jobs = nullptr;
    // Called when a mesh is first needed, which is during Step or a query.
    AssetLoader load_asset;
    PhysicsLayers layers;
    Vec3 gravity = Vec3(0, -9.81f, 0);
    // More are left out, with a message.
    uint32_t max_bodies = 65'536;
  };

  // `scene` must outlive the world.
  PhysicsWorld(Scene& scene, Options options);
  ~PhysicsWorld();
  PhysicsWorld(const PhysicsWorld&) = delete;
  PhysicsWorld& operator=(const PhysicsWorld&) = delete;

  // Advances by `delta` seconds, and moves the entities of dynamic bodies and
  // characters.
  void Step(float delta);

  // What happened in the last Step, in an order that is the same in each run.
  std::span<const ContactEvent> events() const;

  // The bodies that moved in the last Step, including kinematic ones, for
  // drawing what happened in between. If the game puts a body elsewhere, the
  // way there is not part of it, unless the body is kinematic.
  std::span<const BodyMotion> motions() const;

  // ---- Bodies -------------------------------------------------------------
  // These fail unless `entity` has a dynamic body, or if a number is not
  // finite. All of them wake the body, except for the ones that only read.

  // Meters per second. Also works for characters, for which it is how they
  // really moved in the last Step.
  StatusOr<Vec3> Velocity(Entity entity);
  StatusOr<Vec3> AngularVelocity(Entity entity);  // Radians per second.
  Status SetVelocity(Entity entity, const Vec3& velocity);
  Status SetAngularVelocity(Entity entity, const Vec3& velocity);
  // Forces act during the next Step only. `point` is in world space, and the
  // center of mass if it is missing.
  Status AddForce(Entity entity, const Vec3& newtons,
                  const std::optional<Vec3>& point = {});
  Status AddTorque(Entity entity, const Vec3& newton_meters);
  // Changes the velocity at once.
  Status AddImpulse(Entity entity, const Vec3& newton_seconds,
                    const std::optional<Vec3>& point = {});
  Status Wake(Entity entity);
  // Until something touches it.
  Status Sleep(Entity entity);
  StatusOr<bool> IsAsleep(Entity entity);

  // ---- Characters ---------------------------------------------------------
  // These fail unless `entity` has a CharacterController that can move.

  // Moves with this velocity during the next Step, as far as nothing is in the
  // way. Gravity is up to the game: add it to the velocity while the character
  // is not on the ground. On the ground, the velocity is relative to it, unless
  // it goes up. Fails if a number is not finite.
  Status MoveCharacter(Entity entity, const Vec3& velocity);
  // Whether it stands on something that is not too steep. This can be false for
  // a step at an edge, so games should allow jumps a moment later too.
  StatusOr<bool> IsGrounded(Entity entity);
  // Points away from the ground. Nothing if the character is not on any.
  StatusOr<std::optional<Vec3>> GroundNormal(Entity entity);

  // ---- Queries ------------------------------------------------------------
  // `direction` need not have length 1. The result is empty if it is zero, or
  // if any number is not finite.

  // The closest collider that the ray hits.
  std::optional<QueryHit> Raycast(const Vec3& origin, const Vec3& direction,
                                  float distance,
                                  const QueryOptions& options = {});
  // Where the ray first hits each collider, from near to far.
  std::vector<QueryHit> RaycastAll(const Vec3& origin, const Vec3& direction,
                                   float distance,
                                   const QueryOptions& options = {});
  // The first collider that a moving sphere hits. `radius` and `distance` can
  // be 10 km at most; larger numbers count as that.
  std::optional<QueryHit> SphereCast(const Vec3& origin, float radius,
                                     const Vec3& direction, float distance,
                                     const QueryOptions& options = {});
  // The colliders that touch a box or sphere, each once.
  std::vector<Entity> OverlapBox(const Vec3& center, const Vec3& size,
                                 const Quat& rotation,
                                 const QueryOptions& options = {});
  std::vector<Entity> OverlapSphere(const Vec3& center, float radius,
                                    const QueryOptions& options = {});

  // ---- Settings -----------------------------------------------------------

  const Vec3& gravity() const;
  // Wakes all bodies. Ignored if a number is not finite.
  void SetGravity(const Vec3& gravity);
  const PhysicsLayers& layers() const;
  // The layers must exist.
  void SetLayerCollision(int a, int b, bool enabled);
  // Builds shapes again whose meshes have changed.
  void ReloadMeshes(std::span<const AssetId> ids);

 private:
  class Impl;
  const std::unique_ptr<Impl> impl_;
};

}  // namespace moengine

#endif  // MOENGINE_PHYSICS_PHYSICS_WORLD_H_
