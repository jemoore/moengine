// Turns what Jolt reports about contacts into events for the game.

#ifndef MOENGINE_PHYSICS_SRC_CONTACTS_H_
#define MOENGINE_PHYSICS_SRC_CONTACTS_H_

#include "jolt.h"
//
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/ContactListener.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <unordered_map>
#include <vector>

#include "character.h"
#include "collider_records.h"
#include "moengine/physics/physics_world.h"

namespace moengine {

struct SimulatedBody {
  // Counts up, so that it gives the same order in each run. Stays the same if
  // the body has to be created again.
  uint64_t serial = 0;
  BodyRecord wanted;
  // Those of `wanted` that could be built, in the order of the shape's parts.
  std::vector<ColliderRecord> colliders;
  JPH::BodyID id;  // Invalid if nothing is simulated.

  // For kinematic bodies: where the last step ended.
  Trs stepped_pose;
  bool is_moving = false;
  // Null if it is none.
  std::unique_ptr<Character> character;
  // The character does not know yet what is around it.
  bool must_look_around = false;
  uint64_t last_seen = 0;
};

// Jolt's body holds a pointer to ours.
inline const SimulatedBody& Simulated(const JPH::Body& body) {
  // NOLINTNEXTLINE(performance-no-int-to-ptr): Jolt has only a number for it.
  return *reinterpret_cast<const SimulatedBody*>(body.GetUserData());
}

// The collider that a part of the shape belongs to.
const ColliderRecord& FindCollider(const JPH::Body& body,
                                   const JPH::SubShapeID& part);

class ContactTracker final : public JPH::ContactListener {
 public:
  // `layers` must outlive this.
  explicit ContactTracker(const PhysicsLayers& layers) : layers_(layers) {}

  JPH::ValidateResult OnContactValidate(
      const JPH::Body& body1, const JPH::Body& body2, JPH::RVec3Arg base,
      const JPH::CollideShapeResult& result) override;
  void OnContactAdded(const JPH::Body& body1, const JPH::Body& body2,
                      const JPH::ContactManifold& manifold,
                      JPH::ContactSettings& settings) override;
  void OnContactPersisted(const JPH::Body& body1, const JPH::Body& body2,
                          const JPH::ContactManifold& manifold,
                          JPH::ContactSettings& settings) override;
  void OnContactRemoved(const JPH::SubShapeIDPair& pair) override;

  // Call it after each step. `is_asleep` says whether the body with a serial
  // number exists and is not active.
  void FinishStep(const std::function<bool(uint64_t)>& is_asleep);

  std::span<const ContactEvent> events() const { return events_; }

 private:
  // Two colliders. An entity can have several of them with different shapes,
  // which count as one, except that triggers are told apart.
  struct Key {
    uint64_t body_a = 0;  // Serial numbers. The first is the lower one.
    uint64_t body_b = 0;
    Entity collider_a = kNullEntity;
    Entity collider_b = kNullEntity;
    bool is_trigger = false;

    friend auto operator<=>(const Key&, const Key&) = default;
  };
  struct Added {
    Key key;
    JPH::SubShapeIDPair pair;
    ContactEvent event;
  };
  struct Contact {
    int parts = 0;  // How many pairs of shape parts touch now.
    ContactEvent event;
  };
  struct PairHash {
    size_t operator()(const JPH::SubShapeIDPair& pair) const {
      return static_cast<size_t>(pair.GetHash());
    }
  };

  static void Combine(const ColliderRecord& a, const ColliderRecord& b,
                      JPH::ContactSettings& settings);

  const PhysicsLayers& layers_;

  std::mutex mutex_;
  std::vector<Added> added_;                  // Guarded by mutex_.
  std::vector<JPH::SubShapeIDPair> removed_;  // Guarded by mutex_.

  std::unordered_map<JPH::SubShapeIDPair, Key, PairHash> pairs_;
  std::map<Key, Contact> contacts_;
  // Those without any part that touches. Jolt also reports contacts as removed
  // when bodies fall asleep, although they still touch.
  std::set<Key> resting_;
  std::vector<ContactEvent> events_;
};

}  // namespace moengine

#endif  // MOENGINE_PHYSICS_SRC_CONTACTS_H_
