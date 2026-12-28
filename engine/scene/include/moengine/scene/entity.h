// Handles to entities.

#ifndef MOENGINE_SCENE_ENTITY_H_
#define MOENGINE_SCENE_ENTITY_H_

#include <cstdint>

namespace moengine {

// Refers to an entity of one scene while the program runs. Files use EntityId.
//
// Half of the bits count how often a slot was reused. A handle to a destroyed
// entity is therefore recognized, and does not refer to a newer one.
enum class Entity : uint64_t {};

inline constexpr Entity kNullEntity{~uint64_t{0}};

}  // namespace moengine

#endif  // MOENGINE_SCENE_ENTITY_H_
