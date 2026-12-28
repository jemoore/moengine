// 128-bit identifiers that stay the same across saves, renames and machines.

#ifndef MOENGINE_CORE_UUID_H_
#define MOENGINE_CORE_UUID_H_

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#include "moengine/core/status.h"

namespace moengine {

class Uuid {
 public:
  // The nil UUID, meaning "none".
  constexpr Uuid() = default;
  constexpr explicit Uuid(const std::array<uint8_t, 16>& bytes)
      : bytes_(bytes) {}

  // A version 4 UUID from the operating system's random source.
  static Uuid Random();

  // Always the same UUID for the same pair, on every platform. Files depend on
  // the result, so it must never change.
  static Uuid Derive(const Uuid& space, const Uuid& name);

  // Accepts only the 36-character form with dashes, in either letter case.
  static StatusOr<Uuid> Parse(std::string_view text);

  // Lower-case form with dashes.
  std::string ToString() const;

  constexpr bool is_nil() const { return *this == Uuid(); }
  constexpr const std::array<uint8_t, 16>& bytes() const { return bytes_; }

  friend constexpr auto operator<=>(const Uuid&, const Uuid&) = default;

 private:
  std::array<uint8_t, 16> bytes_ = {};
};

// A Uuid that cannot be mixed up with another kind of ID:
//   using EntityId = StrongId<struct EntityIdTag>;
template <typename Tag>
class StrongId {
 public:
  constexpr StrongId() = default;
  constexpr explicit StrongId(const Uuid& uuid) : uuid_(uuid) {}

  static StrongId Random() { return StrongId(Uuid::Random()); }
  // See Uuid::Derive.
  static StrongId Derive(const StrongId& space, const StrongId& name) {
    return StrongId(Uuid::Derive(space.uuid_, name.uuid_));
  }
  static StatusOr<StrongId> Parse(std::string_view text) {
    MO_ASSIGN_OR_RETURN(const Uuid uuid, Uuid::Parse(text));
    return StrongId(uuid);
  }

  std::string ToString() const { return uuid_.ToString(); }
  constexpr bool is_nil() const { return uuid_.is_nil(); }
  constexpr const Uuid& uuid() const { return uuid_; }

  friend constexpr auto operator<=>(const StrongId&, const StrongId&) = default;

 private:
  Uuid uuid_;
};

}  // namespace moengine

template <>
struct std::hash<moengine::Uuid> {
  size_t operator()(const moengine::Uuid& uuid) const noexcept;
};

template <typename Tag>
struct std::hash<moengine::StrongId<Tag>> {
  size_t operator()(const moengine::StrongId<Tag>& id) const noexcept {
    return std::hash<moengine::Uuid>()(id.uuid());
  }
};

#endif  // MOENGINE_CORE_UUID_H_
