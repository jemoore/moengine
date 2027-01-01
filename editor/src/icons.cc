#include "icons.h"

#include <cstddef>
#include <format>
#include <span>
#include <utility>

#include "moengine/editor/texture_builder.h"

namespace moengine {
namespace {

void AppendBigEndian(std::string& data, size_t value) {
  for (int shift = 24; shift >= 0; shift -= 8) {
    data += static_cast<char>(static_cast<uint8_t>(value >> shift));
  }
}

}  // namespace

StatusOr<DecodedImage> DecodeIcon(std::string_view png) {
  constexpr uint32_t kMinSize = 256;
  MO_ASSIGN_OR_RETURN(DecodedImage image, DecodeImage(png));
  if (image.width != image.height || image.width < kMinSize) {
    return Status(StatusCode::kInvalidArgument,
                  std::format("an icon must be square, with at least {0} x {0} "
                              "pixels, but this has {1} x {2}",
                              kMinSize, image.width, image.height));
  }
  return image;
}

std::string EncodeWindowIcon(const DecodedImage& image) {
  return EncodeTexture(BuildTexture(image, {.max_size = 256}));
}

StatusOr<std::vector<IconImage>> MakeIcon(const DecodedImage& image) {
  std::vector<IconImage> images;
  for (const uint32_t size : {1024u, 512u, 256u, 128u, 64u, 48u, 32u, 16u}) {
    if (size > image.width) continue;
    const Texture scaled = BuildTexture(
        image, {.max_size = static_cast<int>(size), .mipmaps = false});
    const std::string& pixels = scaled.mips.front();
    MO_ASSIGN_OR_RETURN(
        std::string file,
        EncodePng(size, size,
                  std::span(reinterpret_cast<const uint8_t*>(pixels.data()),
                            pixels.size())));
    images.push_back({.size = size, .png = std::move(file)});
  }
  return images;
}

std::string EncodeIcns(const std::vector<IconImage>& images) {
  // Some sizes have two names: once as they are, and once for displays with two
  // pixels per point, where they stand for half of that size.
  constexpr std::pair<const char*, uint32_t> kTypes[] = {
      {"ic10", 1024}, {"ic09", 512}, {"ic14", 512}, {"ic08", 256},
      {"ic13", 256},  {"ic07", 128}, {"ic12", 64},  {"ic11", 32}};
  std::string entries;
  for (const auto& [type, size] : kTypes) {
    for (const IconImage& image : images) {
      if (image.size != size) continue;
      entries += type;
      AppendBigEndian(entries, image.png.size() + 8);
      entries += image.png;
    }
  }
  std::string file = "icns";
  AppendBigEndian(file, entries.size() + 8);
  return file + entries;
}

}  // namespace moengine
