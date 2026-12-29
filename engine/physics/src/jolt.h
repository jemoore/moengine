// Jolt's basic header, which must come before its others, and conversions.

#ifndef MOENGINE_PHYSICS_SRC_JOLT_H_
#define MOENGINE_PHYSICS_SRC_JOLT_H_

// clang-format off
#include <Jolt/Jolt.h>
// clang-format on

#include <cmath>

#include "moengine/core/math.h"

namespace moengine {

inline JPH::Vec3 ToJolt(const Vec3& v) { return {v.x, v.y, v.z}; }
inline JPH::Quat ToJolt(const Quat& q) { return {q.x, q.y, q.z, q.w}; }
inline Vec3 FromJolt(JPH::Vec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
inline Quat FromJolt(JPH::QuatArg q) {
  return {q.GetW(), q.GetX(), q.GetY(), q.GetZ()};
}

inline bool IsFinite(const Vec3& v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

}  // namespace moengine

#endif  // MOENGINE_PHYSICS_SRC_JOLT_H_
