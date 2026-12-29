#include "character.h"

#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLockInterface.h>
#include <Jolt/Physics/Collision/ShapeFilter.h>

#include <algorithm>
#include <cmath>

#include "contacts.h"

namespace moengine {

Character::Character(JPH::PhysicsSystem& system, const PhysicsLayers& layers,
                     JPH::TempAllocator& memory, const Options& options)
    : system_(system),
      layers_(layers),
      memory_(memory),
      layer_(options.layer),
      collider_layer_(options.collider_layer),
      padding_(options.padding),
      radius_(options.radius) {
  JPH::CharacterVirtualSettings settings;
  settings.mShape = options.shape;
  settings.mCharacterPadding = options.padding;
  // The default comes from a counter that all worlds share.
  settings.mID = JPH::CharacterID(static_cast<uint32_t>(options.serial));
  settings.mEnhancedInternalEdgeRemoval = true;
  jolt_ = new JPH::CharacterVirtual(&settings, ToJolt(options.pose.position),
                                    JPH::Quat::sIdentity(), &system_);
  SetRotation(options.pose.rotation);
  jolt_->SetListener(this);
}

void Character::SetRotation(const Quat& rotation) {
  const JPH::Quat normalized = ToJolt(glm::normalize(rotation));
  jolt_->SetRotation(normalized);
  // Jolt lifts the shape by the padding, because it expects the origin of a
  // character at its feet. Ours can be anywhere, so this undoes it.
  jolt_->SetShapeOffset(normalized.Conjugated() * JPH::Vec3(0, -padding_, 0));
}

void Character::Teleport(JPH::BodyID body, const Vec3& position) {
  jolt_->SetPosition(ToJolt(position));
  jolt_->RefreshContacts(system_.GetDefaultBroadPhaseLayerFilter(layer_),
                         system_.GetDefaultLayerFilter(layer_),
                         JPH::IgnoreSingleBodyFilter(body), {}, memory_);
}

Vec3 Character::Move(JPH::BodyID body, const CharacterController& settings,
                     const Quat& rotation, const Vec3& gravity, float delta) {
  SetRotation(rotation);
  jolt_->SetMaxSlopeAngle(settings.max_slope);
  jolt_->SetMaxStrength(settings.push_force);

  Vec3 velocity = wanted_velocity_;
  wanted_velocity_ = Vec3(0);
  if (velocity.y <= 0 && GroundNormal()) {
    jolt_->UpdateGroundVelocity();
    velocity += FromJolt(jolt_->GetGroundVelocity());
  }
  jolt_->SetLinearVelocity(ToJolt(velocity));

  // An edge that the round end touches lower than this is as good as a slope
  // that is not too steep. It gets over that without a step.
  const float climbs_anyway = radius_ * (1 - std::cos(settings.max_slope));
  const float step_up = std::max(settings.step_height - climbs_anyway, 0.0f);
  JPH::CharacterVirtual::ExtendedUpdateSettings steps;
  steps.mStickToFloorStepDown = JPH::Vec3(0, -settings.step_height, 0);
  steps.mWalkStairsStepUp = JPH::Vec3(0, step_up, 0);
  const Vec3 before = FromJolt(jolt_->GetPosition());
  jolt_->ExtendedUpdate(delta, ToJolt(gravity), steps,
                        system_.GetDefaultBroadPhaseLayerFilter(layer_),
                        system_.GetDefaultLayerFilter(layer_),
                        JPH::IgnoreSingleBodyFilter(body), {}, memory_);
  const Vec3 after = FromJolt(jolt_->GetPosition());
  if (!IsFinite(after)) {
    Teleport(body, before);
    velocity_ = Vec3(0);
    return before;
  }
  velocity_ = (after - before) / delta;
  return after;
}

std::optional<Vec3> Character::GroundNormal() const {
  if (jolt_->GetGroundState() !=
      JPH::CharacterVirtual::EGroundState::OnGround) {
    return {};
  }
  return FromJolt(jolt_->GetGroundNormal());
}

bool Character::OnContactValidate(const JPH::CharacterVirtual* /*character*/,
                                  const JPH::CharacterContact& contact) {
  const JPH::Body* const other =
      system_.GetBodyLockInterfaceNoLock().TryGetBody(contact.mBodyB);
  if (!other) return false;
  const ColliderRecord& collider = FindCollider(*other, contact.mSubShapeIDB);
  return !collider.is_trigger &&
         layers_.Collide(collider_layer_, collider.layer);
}

}  // namespace moengine
