#include "moengine/editor/image.h"

#include <array>
#include <cstddef>
#include <cstdlib>
#include <format>
#include <limits>
#include <memory>

#include "moengine/assets/texture.h"
#include "moengine/core/check.h"

namespace {

// Stops a small file from expanding to more memory than any allowed image
// needs, which is 8 bytes per pixel and one more per row.
constexpr size_t kMaxAllocation = size_t{1} << 30;

void* LimitedMalloc(size_t size) {
  return size <= kMaxAllocation ? std::malloc(size) : nullptr;
}
void* LimitedRealloc(void* memory, size_t size) {
  return size <= kMaxAllocation ? std::realloc(memory, size) : nullptr;
}

}  // namespace

#define STBI_MALLOC(size) LimitedMalloc(size)
#define STBI_REALLOC(memory, size) LimitedRealloc(memory, size)
#define STBI_FREE(memory) std::free(memory)
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
// GCC blames the library's casts of the results of these macros on this file.
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wold-style-cast"
#endif
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif

namespace moengine {
namespace {

constexpr std::string_view kPngSignature = "\x89PNG\r\n\x1a\n";
constexpr std::string_view kJpegStart = "\xFF\xD8\xFF";
constexpr std::string_view kJpegEnd = "\xFF\xD9";

Status Damaged(std::string_view reason) {
  return Status(StatusCode::kDataLoss,
                std::format("damaged image: {}", reason));
}

uint32_t BigEndian(std::string_view bytes) {
  uint32_t value = 0;
  for (const char c : bytes.substr(0, 4)) {
    value = value << 8 | static_cast<uint8_t>(c);
  }
  return value;
}

uint32_t Crc32(std::string_view data) {
  static constexpr std::array<uint32_t, 256> kTable = [] {
    std::array<uint32_t, 256> table = {};
    for (uint32_t i = 0; i < table.size(); ++i) {
      uint32_t value = i;
      for (int bit = 0; bit < 8; ++bit) {
        value = value & 1 ? 0xEDB88320u ^ (value >> 1) : value >> 1;
      }
      table[i] = value;
    }
    return table;
  }();
  uint32_t crc = ~0u;
  for (const char c : data) {
    crc = kTable[(crc ^ static_cast<uint8_t>(c)) & 0xFF] ^ (crc >> 8);
  }
  return ~crc;
}

// stb_image skips the checksums, so a damaged file would give a wrong picture.
Status CheckPng(std::string_view file) {
  file.remove_prefix(kPngSignature.size());
  while (true) {
    // Each chunk has a length, a type, data and a checksum of type and data.
    if (file.size() < 12) return Damaged("it ends too early");
    const uint32_t length = BigEndian(file);
    if (length > file.size() - 12) return Damaged("it ends too early");
    const std::string_view content = file.substr(4, size_t{length} + 4);
    if (Crc32(content) != BigEndian(file.substr(size_t{length} + 8))) {
      return Damaged("wrong checksum");
    }
    if (content.starts_with("IEND")) return OkStatus();
    file.remove_prefix(size_t{length} + 12);
  }
}

}  // namespace

StatusOr<DecodedImage> DecodeImage(std::string_view file) {
  if (file.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
    return Status(StatusCode::kResourceExhausted,
                  "the image file is too large");
  }
  if (file.starts_with(kPngSignature)) {
    MO_RETURN_IF_ERROR(CheckPng(file));
  } else if (file.starts_with(kJpegStart)) {
    // Without this check, the missing part would be gray.
    if (file.rfind(kJpegEnd) == std::string_view::npos) {
      return Damaged("it ends too early");
    }
  } else {
    return Status(StatusCode::kInvalidArgument, "not a PNG or JPEG image");
  }

  const auto* const bytes = reinterpret_cast<const stbi_uc*>(file.data());
  const int size = static_cast<int>(file.size());
  int width = 0;
  int height = 0;
  int channels = 0;
  if (stbi_info_from_memory(bytes, size, &width, &height, &channels) == 0) {
    return Damaged(stbi_failure_reason());
  }
  if (width < 1 || height < 1) return Damaged("it has no pixels");
  if (width > static_cast<int>(kMaxTextureSize) ||
      height > static_cast<int>(kMaxTextureSize) ||
      static_cast<uint64_t>(width) * static_cast<uint64_t>(height) >
          kMaxImagePixels) {
    return Status(
        StatusCode::kResourceExhausted,
        std::format("the image is too large: {} x {}", width, height));
  }
  const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> data(
      stbi_load_from_memory(bytes, size, &width, &height, &channels,
                            STBI_rgb_alpha),
      &stbi_image_free);
  if (!data) return Damaged(stbi_failure_reason());
  DecodedImage image{.width = static_cast<uint32_t>(width),
                     .height = static_cast<uint32_t>(height),
                     .pixels = {}};
  image.pixels.assign(reinterpret_cast<const char*>(data.get()),
                      size_t{image.width} * image.height * 4);
  return image;
}

StatusOr<std::string> EncodePng(uint32_t width, uint32_t height,
                                std::span<const uint8_t> pixels) {
  MO_CHECK(pixels.size() == size_t{width} * height * 4, "wrong size");
  std::string file;
  const auto append = [](void* context, void* data, int size) {
    static_cast<std::string*>(context)->append(static_cast<const char*>(data),
                                               static_cast<size_t>(size));
  };
  const bool ok =
      width > 0 && height > 0 && size_t{width} * height <= kMaxImagePixels &&
      stbi_write_png_to_func(append, &file, static_cast<int>(width),
                             static_cast<int>(height), 4, pixels.data(),
                             static_cast<int>(width * 4)) != 0;
  if (!ok) return Status(StatusCode::kInternal, "cannot encode a PNG");
  return file;
}

}  // namespace moengine
