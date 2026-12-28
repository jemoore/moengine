#include "moengine/assets/texture.h"

#include <algorithm>
#include <bit>

#include "moengine/assets/binary.h"
#include "moengine/assets/cooked_file.h"
#include "moengine/core/check.h"

namespace moengine {
namespace {

constexpr uint32_t kVersion = 1;
constexpr uint64_t kBytesPerPixel = 4;

uint64_t LevelBytes(const Texture& texture, uint32_t level) {
  return uint64_t{MipSize(texture.width, level)} *
         MipSize(texture.height, level) * kBytesPerPixel;
}

bool HasValidHeader(const Texture& texture, uint64_t mip_count) {
  return (texture.format == TextureFormat::kRgba8 ||
          texture.format == TextureFormat::kRgba8Srgb) &&
         texture.width >= 1 && texture.width <= kMaxTextureSize &&
         texture.height >= 1 && texture.height <= kMaxTextureSize &&
         (mip_count == 1 ||
          mip_count == FullMipCount(texture.width, texture.height));
}

}  // namespace

uint32_t FullMipCount(uint32_t width, uint32_t height) {
  return static_cast<uint32_t>(std::bit_width(std::max(width, height)));
}

std::string EncodeTexture(const Texture& texture) {
  MO_CHECK(HasValidHeader(texture, texture.mips.size()), "invalid texture");
  BinaryWriter writer;
  writer.U32(static_cast<uint32_t>(texture.format));
  writer.U32(texture.width);
  writer.U32(texture.height);
  writer.U32(static_cast<uint32_t>(texture.mips.size()));
  for (uint32_t i = 0; i < texture.mips.size(); ++i) {
    MO_CHECK(texture.mips[i].size() == LevelBytes(texture, i),
             "a texture level has the wrong size");
    writer.Bytes(texture.mips[i]);
  }
  return EncodeCookedFile(AssetType::kTexture, kVersion, writer.data());
}

StatusOr<Texture> DecodeTexture(std::string_view file) {
  MO_ASSIGN_OR_RETURN(const std::string_view payload,
                      DecodeCookedFile(file, AssetType::kTexture, kVersion));
  BinaryReader reader(payload);
  Texture texture;
  texture.format = static_cast<TextureFormat>(reader.U32());
  texture.width = reader.U32();
  texture.height = reader.U32();
  const uint32_t mip_count = reader.U32();
  MO_RETURN_IF_ERROR(reader.status());
  if (!HasValidHeader(texture, mip_count)) {
    return Status(StatusCode::kDataLoss, "invalid texture header");
  }
  for (uint32_t i = 0; i < mip_count; ++i) {
    texture.mips.emplace_back(reader.Bytes(LevelBytes(texture, i)));
  }
  MO_RETURN_IF_ERROR(reader.Finish());
  return texture;
}

}  // namespace moengine
