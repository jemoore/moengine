#include "moengine/editor/texture_builder.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "moengine/core/check.h"
#include "moengine/core/math.h"

namespace moengine {
namespace {

// Values that can be averaged: linear colors, plain numbers, or directions.
struct FloatImage {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<Vec4> pixels;
};

uint8_t ByteFromFloat(float value) {
  return static_cast<uint8_t>(
      std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
}

class PixelDecoder {
 public:
  explicit PixelDecoder(TextureUsage usage) {
    for (size_t i = 0; i < rgb_.size(); ++i) {
      const float value = static_cast<float>(i) / 255.0f;
      alpha_[i] = value;
      rgb_[i] = value;
      if (usage == TextureUsage::kColor) rgb_[i] = LinearFromSrgb(value);
      if (usage == TextureUsage::kNormal) rgb_[i] = value * 2.0f - 1.0f;
    }
  }

  Vec4 operator()(const DecodedImage& image, uint32_t x, uint32_t y) const {
    const size_t start = (size_t{y} * image.width + x) * 4;
    const auto channel = [&](size_t i) {
      return static_cast<uint8_t>(image.pixels[start + i]);
    };
    return {rgb_[channel(0)], rgb_[channel(1)], rgb_[channel(2)],
            alpha_[channel(3)]};
  }

 private:
  std::array<float, 256> rgb_ = {};
  std::array<float, 256> alpha_ = {};
};

std::string EncodePixels(const FloatImage& image, TextureUsage usage) {
  std::string result;
  result.reserve(image.pixels.size() * 4);
  for (const Vec4& pixel : image.pixels) {
    Vec3 rgb(pixel);
    if (usage == TextureUsage::kColor) {
      rgb = SrgbFromLinear(rgb);
    } else if (usage == TextureUsage::kNormal) {
      rgb = rgb * 0.5f + 0.5f;
    }
    for (const float value : {rgb.x, rgb.y, rgb.z, pixel.w}) {
      result += static_cast<char>(ByteFromFloat(value));
    }
  }
  return result;
}

// The source pixels that a target pixel covers, and how much of each.
struct Footprint {
  uint32_t first = 0;
  std::vector<float> weights;
};

std::vector<Footprint> Footprints(uint32_t from, uint32_t to) {
  std::vector<Footprint> result(to);
  for (uint32_t i = 0; i < to; ++i) {
    // In units of 1/to of a source pixel, which makes all of them whole.
    const uint64_t begin = uint64_t{i} * from;
    const uint64_t end = begin + from;
    const uint64_t first = begin / to;
    result[i].first = static_cast<uint32_t>(first);
    for (uint64_t k = first; k * to < end; ++k) {
      const uint64_t covered =
          std::min(end, (k + 1) * to) - std::max(begin, k * to);
      result[i].weights.push_back(static_cast<float>(covered));
    }
  }
  return result;
}

// `pixel(x, y)` gives the source, which is not smaller than the result.
template <typename PixelFunction>
FloatImage Shrink(uint32_t from_width, uint32_t from_height, uint32_t width,
                  uint32_t height, TextureUsage usage,
                  const PixelFunction& pixel) {
  const std::vector<Footprint> columns = Footprints(from_width, width);
  const std::vector<Footprint> rows = Footprints(from_height, height);
  FloatImage result{.width = width, .height = height, .pixels = {}};
  result.pixels.reserve(size_t{width} * height);
  for (const Footprint& row : rows) {
    for (const Footprint& column : columns) {
      Vec3 rgb_sum(0);
      float rgb_weight = 0;
      float alpha_sum = 0;
      float weight_sum = 0;
      for (uint32_t v = 0; v < row.weights.size(); ++v) {
        for (uint32_t u = 0; u < column.weights.size(); ++u) {
          const Vec4 value = pixel(column.first + u, row.first + v);
          const float weight = row.weights[v] * column.weights[u];
          // Not zero for transparent pixels: some textures have a color but an
          // alpha of 0 everywhere, because their material ignores alpha.
          constexpr float kLeastAlpha = 1.0f / 1024;
          const float weight_of_rgb =
              usage == TextureUsage::kColor
                  ? weight * std::max(value.w, kLeastAlpha)
                  : weight;
          rgb_sum += Vec3(value) * weight_of_rgb;
          rgb_weight += weight_of_rgb;
          alpha_sum += value.w * weight;
          weight_sum += weight;
        }
      }
      Vec3 rgb = rgb_sum / rgb_weight;
      if (usage == TextureUsage::kNormal) {
        const float length = glm::length(rgb);
        // Opposite directions cancel out. Then assume a flat surface.
        rgb = length > 1e-4f ? rgb / length : Vec3(0, 0, 1);
      }
      result.pixels.emplace_back(rgb, alpha_sum / weight_sum);
    }
  }
  return result;
}

// `size` scaled like `larger` to `max_size`, rounded.
uint32_t ScaledSize(uint32_t size, uint32_t larger, uint32_t max_size) {
  if (larger <= max_size) return size;
  const uint64_t scaled =
      (uint64_t{size} * max_size + uint64_t{larger} / 2) / larger;
  return static_cast<uint32_t>(std::max<uint64_t>(scaled, 1));
}

}  // namespace

Texture BuildTexture(const DecodedImage& image,
                     const TextureSettings& settings) {
  MO_CHECK(image.width > 0 && image.height > 0 &&
               image.pixels.size() == size_t{image.width} * image.height * 4,
           "invalid image");
  MO_CHECK(settings.max_size >= 1 &&
               settings.max_size <= static_cast<int>(kMaxTextureSize),
           "invalid maximum size");
  const auto max_size = static_cast<uint32_t>(settings.max_size);
  const uint32_t larger = std::max(image.width, image.height);
  const TextureUsage usage = settings.usage;
  Texture texture{.format = usage == TextureUsage::kColor
                                ? TextureFormat::kRgba8Srgb
                                : TextureFormat::kRgba8,
                  .width = ScaledSize(image.width, larger, max_size),
                  .height = ScaledSize(image.height, larger, max_size),
                  .mips = {}};

  const PixelDecoder decode(usage);
  const auto shrink_image = [&](uint32_t width, uint32_t height) {
    return Shrink(image.width, image.height, width, height, usage,
                  [&](uint32_t x, uint32_t y) { return decode(image, x, y); });
  };
  // Empty as long as the only level is the unchanged image, which would take
  // four times the memory of the image.
  FloatImage last;
  if (larger > max_size) {
    last = shrink_image(texture.width, texture.height);
    texture.mips.push_back(EncodePixels(last, usage));
  } else {
    texture.mips.push_back(image.pixels);
  }
  const uint32_t count =
      settings.mipmaps ? FullMipCount(texture.width, texture.height) : 1;
  for (uint32_t level = 1; level < count; ++level) {
    const uint32_t width = MipSize(texture.width, level);
    const uint32_t height = MipSize(texture.height, level);
    last = last.pixels.empty()
               ? shrink_image(width, height)
               : Shrink(last.width, last.height, width, height, usage,
                        [&](uint32_t x, uint32_t y) {
                          return last.pixels[size_t{y} * last.width + x];
                        });
    texture.mips.push_back(EncodePixels(last, usage));
  }
  return texture;
}

}  // namespace moengine
