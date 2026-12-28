#include "moengine/assets/cooked_file.h"

#include <format>

#include "moengine/assets/binary.h"
#include "moengine/assets/content_hash.h"

namespace moengine {
namespace {

// The bytes after "MOA" make it obvious when a program that converts line ends
// has damaged the file.
constexpr std::string_view kMagic = "MOA\r\n\x1a\n\x01";

// Covers the header too, or damage to the type would look like another type.
ContentHash HashOf(AssetType type, uint32_t version, std::string_view payload) {
  return ContentHasher()
      .Add(uint64_t{static_cast<uint32_t>(type)})
      .Add(uint64_t{version})
      .Add(payload)
      .Finish();
}

}  // namespace

std::string_view AssetTypeName(AssetType type) {
  switch (type) {
    case AssetType::kMesh:
      return "mesh";
    case AssetType::kTexture:
      return "texture";
    case AssetType::kEnvironment:
      return "environment";
    case AssetType::kMaterial:
      return "material";
    case AssetType::kPrefab:
      return "prefab";
    case AssetType::kScene:
      return "scene";
    case AssetType::kScript:
      return "script";
    case AssetType::kAudio:
      return "audio";
    case AssetType::kFont:
      return "font";
  }
  return "unknown";
}

std::string EncodeCookedFile(AssetType type, uint32_t version,
                             std::string_view payload) {
  const ContentHash hash = HashOf(type, version, payload);
  BinaryWriter writer;
  writer.Bytes(kMagic);
  writer.U32(static_cast<uint32_t>(type));
  writer.U32(version);
  for (const uint8_t byte : hash.bytes) writer.U8(byte);
  writer.String(payload);
  return writer.Take();
}

StatusOr<std::string_view> DecodeCookedFile(std::string_view file,
                                            AssetType type, uint32_t version) {
  BinaryReader reader(file);
  if (reader.Bytes(kMagic.size()) != kMagic) {
    return Status(StatusCode::kDataLoss, "not a cooked asset");
  }
  const auto found_type = static_cast<AssetType>(reader.U32());
  const uint32_t found_version = reader.U32();
  ContentHash hash;
  for (uint8_t& byte : hash.bytes) byte = reader.U8();
  const std::string_view payload = reader.String();
  MO_RETURN_IF_ERROR(reader.Finish().WithContext("damaged asset"));
  if (HashOf(found_type, found_version, payload) != hash) {
    return Status(StatusCode::kDataLoss, "damaged asset: wrong checksum");
  }
  if (found_type != type || found_version != version) {
    return Status(
        StatusCode::kFailedPrecondition,
        std::format("expected a {} of version {}, but found a {} of version {}",
                    AssetTypeName(type), version, AssetTypeName(found_type),
                    found_version));
  }
  return payload;
}

}  // namespace moengine
