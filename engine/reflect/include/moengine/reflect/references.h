// Field types that refer to entities and assets.

#ifndef MOENGINE_REFLECT_REFERENCES_H_
#define MOENGINE_REFLECT_REFERENCES_H_

#include <string>

#include "moengine/core/uuid.h"

namespace moengine {

// Identifies an entity in files. Nil means "none".
using EntityId = StrongId<struct EntityIdTag>;

using AssetId = StrongId<struct AssetIdTag>;

struct AssetRef {
  AssetId id;  // Nil means "none".
  // Where the asset was when the reference was made. Only helps people to read
  // files; the ID decides.
  std::string path;

  friend bool operator==(const AssetRef& a, const AssetRef& b) {
    return a.id == b.id;
  }
};

}  // namespace moengine

#endif  // MOENGINE_REFLECT_REFERENCES_H_
