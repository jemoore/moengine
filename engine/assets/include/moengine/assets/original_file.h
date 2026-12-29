// Assets that are stored as they are, such as sounds, fonts and scripts.

#ifndef MOENGINE_ASSETS_ORIGINAL_FILE_H_
#define MOENGINE_ASSETS_ORIGINAL_FILE_H_

#include <string>
#include <string_view>

#include "moengine/assets/cooked_file.h"
#include "moengine/core/status.h"

namespace moengine {

// Returns a cooked file with the bytes of the source file.
std::string EncodeOriginalFile(AssetType type, std::string_view source);

// The source file. Errors are as for DecodeCookedFile.
StatusOr<std::string> DecodeOriginalFile(std::string_view file, AssetType type);

}  // namespace moengine

#endif  // MOENGINE_ASSETS_ORIGINAL_FILE_H_
