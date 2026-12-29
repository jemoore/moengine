#include "contacts.h"

#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/Shape/CompoundShape.h>

#include <algorithm>
#include <cmath>
#include <tuple>
#include <utility>

namespace moengine {

const ColliderRecord& FindCollider(const JPH::Body& body,
                                   const JPH::SubShapeID& part) {
  const std::vector<ColliderRecord>& colliders = Simulated(body).colliders;
  if (colliders.size() == 1) return colliders[0];
  JPH::SubShapeID rest;
  // JoinShapes always creates this type for several shapes.
  const auto* const shape =
      static_cast<const JPH::CompoundShape*>(body.GetShape());
  return colliders.at(shape->GetSubShapeIndexFromID(part, rest));
}

JPH::ValidateResult ContactTracker::OnContactValidate(
    const JPH::Body& body1, const JPH::Body& body2, JPH::RVec3Arg /*base*/,
    const JPH::CollideShapeResult& result) {
  if (Simulated(body1).colliders.size() == 1 &&
      Simulated(body2).colliders.size() == 1) {
    // The filter for pairs of bodies has already checked it.
    return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
  }
  return layers_.Collide(FindCollider(body1, result.mSubShapeID1).layer,
                         FindCollider(body2, result.mSubShapeID2).layer)
             ? JPH::ValidateResult::AcceptContact
             : JPH::ValidateResult::RejectContact;
}

void ContactTracker::Combine(const ColliderRecord& a, const ColliderRecord& b,
                             JPH::ContactSettings& settings) {
  settings.mCombinedFriction = std::sqrt(a.friction * b.friction);
  settings.mCombinedRestitution = std::max(a.restitution, b.restitution);
  settings.mIsSensor = a.is_trigger || b.is_trigger;
}

void ContactTracker::OnContactAdded(const JPH::Body& body1,
                                    const JPH::Body& body2,
                                    const JPH::ContactManifold& manifold,
                                    JPH::ContactSettings& settings) {
  const ColliderRecord& collider1 = FindCollider(body1, manifold.mSubShapeID1);
  const ColliderRecord& collider2 = FindCollider(body2, manifold.mSubShapeID2);
  Combine(collider1, collider2, settings);

  JPH::Vec3 middle = JPH::Vec3::sZero();
  const JPH::uint count = manifold.mRelativeContactPointsOn1.size();
  for (JPH::uint i = 0; i < count; ++i) {
    middle += manifold.mRelativeContactPointsOn1[i];
  }
  const JPH::Vec3 point =
      manifold.mBaseOffset +
      middle / static_cast<float>(std::max<JPH::uint>(count, 1));
  const JPH::Vec3 velocity =
      body1.GetPointVelocity(point) - body2.GetPointVelocity(point);

  const SimulatedBody* a = &Simulated(body1);
  const SimulatedBody* b = &Simulated(body2);
  const ColliderRecord* collider_a = &collider1;
  const ColliderRecord* collider_b = &collider2;
  JPH::Vec3 normal = manifold.mWorldSpaceNormal;
  const float speed = velocity.Dot(normal);
  if (a->serial > b->serial) {
    std::swap(a, b);
    std::swap(collider_a, collider_b);
    normal = -normal;
  }
  const Added added = {
      .key = {.body_a = a->serial,
              .body_b = b->serial,
              .collider_a = collider_a->entity,
              .collider_b = collider_b->entity,
              .is_trigger = settings.mIsSensor},
      .pair = JPH::SubShapeIDPair(body1.GetID(), manifold.mSubShapeID1,
                                  body2.GetID(), manifold.mSubShapeID2),
      .event = {.kind = ContactEvent::Kind::kEnter,
                .is_trigger = settings.mIsSensor,
                .collider_a = collider_a->entity,
                .collider_b = collider_b->entity,
                .body_a = a->wanted.entity,
                .body_b = b->wanted.entity,
                .point = FromJolt(point),
                .normal = FromJolt(normal),
                .speed = std::max(speed, 0.0f)}};
  const std::scoped_lock lock(mutex_);
  added_.push_back(added);
}

void ContactTracker::OnContactPersisted(const JPH::Body& body1,
                                        const JPH::Body& body2,
                                        const JPH::ContactManifold& manifold,
                                        JPH::ContactSettings& settings) {
  Combine(FindCollider(body1, manifold.mSubShapeID1),
          FindCollider(body2, manifold.mSubShapeID2), settings);
}

void ContactTracker::OnContactRemoved(const JPH::SubShapeIDPair& pair) {
  const std::scoped_lock lock(mutex_);
  removed_.push_back(pair);
}

void ContactTracker::FinishStep(
    const std::function<bool(uint64_t)>& is_asleep) {
  events_.clear();
  const std::scoped_lock lock(mutex_);
  for (const JPH::SubShapeIDPair& pair : removed_) {
    const auto it = pairs_.find(pair);
    if (it == pairs_.end()) continue;
    if (--contacts_.at(it->second).parts == 0) resting_.insert(it->second);
    pairs_.erase(it);
  }
  removed_.clear();

  // Threads added these in any order.
  std::ranges::sort(added_, {}, [](const Added& added) {
    return std::tuple(added.key, added.pair.GetSubShapeID1().GetValue(),
                      added.pair.GetSubShapeID2().GetValue());
  });
  std::vector<ContactEvent> entered;
  for (const Added& added : added_) {
    if (!pairs_.emplace(added.pair, added.key).second) continue;
    const auto [it, is_new] =
        contacts_.try_emplace(added.key, Contact{.event = added.event});
    if (++it->second.parts == 1) resting_.erase(added.key);
    if (is_new) entered.push_back(added.event);
  }
  added_.clear();

  for (auto it = resting_.begin(); it != resting_.end();) {
    if (is_asleep(it->body_a) && is_asleep(it->body_b)) {
      ++it;
      continue;
    }
    ContactEvent event = contacts_.at(*it).event;
    event.kind = ContactEvent::Kind::kExit;
    event.point = event.normal = Vec3(0);
    event.speed = 0;
    events_.push_back(event);
    contacts_.erase(*it);
    it = resting_.erase(it);
  }
  events_.insert(events_.end(), entered.begin(), entered.end());
}

}  // namespace moengine
