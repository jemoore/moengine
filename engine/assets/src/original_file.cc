#include "moengine/assets/original_file.h"

#include <cstdint>

namespace moengine {
namespace {

constexpr uint32_t kVersion = 1;

}  // namespace

std::string EncodeOriginalFile(AssetType type, std::string_view source) {
  return EncodeCookedFile(type, kVersion, source);
}

StatusOr<std::string> DecodeOriginalFile(std::string_view file,
                                         AssetType type) {
  MO_ASSIGN_OR_RETURN(const std::string_view source,
                      DecodeCookedFile(file, type, kVersion));
  return std::string(source);
}

}  // namespace moengine
