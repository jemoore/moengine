#include "moengine/editor/hdr_image.h"

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <string>

#include "moengine/assets/texture.h"
#include "moengine/editor/image.h"

namespace moengine {
namespace {

Status Damaged(std::string_view reason) {
  return Status(StatusCode::kDataLoss,
                std::format("damaged image: {}", reason));
}

Status Unsupported(std::string_view reason) {
  return Status(StatusCode::kInvalidArgument, std::string(reason));
}

// Removes the first line from `rest` and returns it without the line break.
std::optional<std::string_view> TakeLine(std::string_view& rest) {
  const size_t end = rest.find('\n');
  if (end == std::string_view::npos) return std::nullopt;
  std::string_view line = rest.substr(0, end);
  rest.remove_prefix(end + 1);
  if (line.ends_with('\r')) line.remove_suffix(1);
  return line;
}

// Removes `prefix` and a number after it from `text`.
std::optional<uint32_t> TakeNumber(std::string_view prefix,
                                   std::string_view& text) {
  if (!text.starts_with(prefix)) return std::nullopt;
  text.remove_prefix(prefix.size());
  uint32_t value = 0;
  const auto [end, error] =
      std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc()) return std::nullopt;
  text.remove_prefix(static_cast<size_t>(end - text.data()));
  return value;
}

// Red, green, blue and a common exponent.
using Rgbe = std::array<uint8_t, 4>;

Vec3 ColorOf(const Rgbe& pixel) {
  if (pixel[3] == 0) return Vec3(0);
  const float scale = std::ldexp(1.0f, pixel[3] - 128 - 8);
  return Vec3(pixel[0], pixel[1], pixel[2]) * scale;
}

// Rows start like this if they are compressed, which needs a certain width.
bool IsCompressed(std::string_view data, size_t width) {
  return width >= 8 && width < 32768 && data.size() >= 4 && data[0] == 2 &&
         data[1] == 2 && static_cast<uint8_t>(data[2]) < 128;
}

Status ReadCompressedRow(std::string_view& data, std::vector<Rgbe>& row) {
  const size_t width = static_cast<size_t>(static_cast<uint8_t>(data[2])) << 8 |
                       static_cast<uint8_t>(data[3]);
  if (width != row.size()) return Damaged("a row has the wrong width");
  data.remove_prefix(4);
  // First all reds of the row, then all greens, and so on.
  for (size_t channel = 0; channel < 4; ++channel) {
    for (size_t x = 0; x < width;) {
      if (data.size() < 2) return Damaged("it ends too early");
      size_t count = static_cast<uint8_t>(data[0]);
      const bool is_run = count > 128;
      if (is_run) count -= 128;
      if (count == 0 || count > width - x) return Damaged("a row is too long");
      const size_t bytes = is_run ? 1 : count;
      if (data.size() < 1 + bytes) return Damaged("it ends too early");
      for (size_t i = 0; i < count; ++i) {
        row[x++][channel] = static_cast<uint8_t>(data[is_run ? 1 : 1 + i]);
      }
      data.remove_prefix(1 + bytes);
    }
  }
  return OkStatus();
}

Status ReadPlainRow(std::string_view& data, std::vector<Rgbe>& row) {
  if (data.size() < row.size() * 4) return Damaged("it ends too early");
  for (size_t x = 0; x < row.size(); ++x) {
    for (size_t i = 0; i < 4; ++i) {
      row[x][i] = static_cast<uint8_t>(data[x * 4 + i]);
    }
    // An old form of compression that nothing has written for decades.
    if (row[x][0] == 1 && row[x][1] == 1 && row[x][2] == 1) {
      return Unsupported("the compression of this image is not supported");
    }
  }
  data.remove_prefix(row.size() * 4);
  return OkStatus();
}

}  // namespace

StatusOr<HdrImage> DecodeHdrImage(std::string_view file) {
  if (!file.starts_with("#?")) return Unsupported("not a Radiance image");
  bool has_format = false;
  while (true) {
    const auto line = TakeLine(file);
    if (!line) return Damaged("it ends too early");
    if (line->empty()) break;
    if (line->starts_with("FORMAT=")) {
      if (*line != "FORMAT=32-bit_rle_rgbe") {
        return Unsupported(
            "only Radiance images with RGB colors are supported");
      }
      has_format = true;
    }
  }
  if (!has_format) return Damaged("it has no format");

  auto size = TakeLine(file);
  if (!size) return Damaged("it ends too early");
  const auto height = TakeNumber("-Y ", *size);
  const auto width = height ? TakeNumber(" +X ", *size) : std::nullopt;
  if (!width || !size->empty()) {
    return Unsupported("only images that start at the top left are supported");
  }
  if (*width == 0 || *height == 0) return Damaged("it has no pixels");
  if (*width > kMaxTextureSize || *height > kMaxTextureSize ||
      uint64_t{*width} * *height > kMaxImagePixels) {
    return Status(
        StatusCode::kResourceExhausted,
        std::format("the image is too large: {} x {}", *width, *height));
  }
  // Compressed rows take at least this much. Checked before allocating.
  if (file.size() / 4 < *height) return Damaged("it ends too early");

  HdrImage image{.width = *width, .height = *height, .pixels = {}};
  image.pixels.reserve(size_t{*width} * *height);
  std::vector<Rgbe> row(*width);
  for (uint32_t y = 0; y < *height; ++y) {
    MO_RETURN_IF_ERROR(IsCompressed(file, *width) ? ReadCompressedRow(file, row)
                                                  : ReadPlainRow(file, row));
    for (const Rgbe& pixel : row) image.pixels.push_back(ColorOf(pixel));
  }
  return image;
}

}  // namespace moengine
