// The container of cooked assets: what the importers write and the engine
// loads.

#ifndef MOENGINE_ASSETS_COOKED_FILE_H_
#define MOENGINE_ASSETS_COOKED_FILE_H_

#include <cstdint>
#include <string>
#include <string_view>

#include "moengine/core/status.h"

namespace moengine {

// Written to files: never change or reuse a number.
enum class AssetType : uint32_t {
  kMesh = 1,
  kTexture = 2,
  kEnvironment = 3,
  kMaterial = 4,
  kPrefab = 5,
  kScene = 6,
  kScript = 7,
  kAudio = 8,
  kFont = 9,
};

// Lower-case name such as "mesh", or "unknown".
std::string_view AssetTypeName(AssetType type);

// Puts a header before `payload`, with a hash that reveals damage. `version` is
// that of the payload's format.
std::string EncodeCookedFile(AssetType type, uint32_t version,
                             std::string_view payload);

// Checks the header and the hash, and returns the payload as a view of `file`.
// kDataLoss if the file is damaged, and kFailedPrecondition if it holds another
// type or version, which means it must be cooked again.
StatusOr<std::string_view> DecodeCookedFile(std::string_view file,
                                            AssetType type, uint32_t version);

}  // namespace moengine

#endif  // MOENGINE_ASSETS_COOKED_FILE_H_
