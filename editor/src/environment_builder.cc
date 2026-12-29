#include "moengine/editor/environment_builder.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <glm/gtc/packing.hpp>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

#include "moengine/assets/binary.h"
#include "moengine/core/check.h"

namespace moengine {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;

// Far brighter than any sun in an HDRI, but small enough to be added up.
constexpr float kMaxLight = 1e9f;

float Luminance(const Vec3& color) {
  return glm::dot(color, Vec3(0.2126f, 0.7152f, 0.0722f));
}

// The nearest two pixels of `size`, and how much the second one counts.
struct Neighbors {
  int first = 0;
  int second = 0;
  float weight = 0;
};

Neighbors ClampedNeighbors(float position, int size) {
  const float shifted = std::clamp(position * static_cast<float>(size) - 0.5f,
                                   0.0f, static_cast<float>(size - 1));
  const int first = static_cast<int>(shifted);
  return {.first = first,
          .second = std::min(first + 1, size - 1),
          .weight = shifted - static_cast<float>(first)};
}

Vec3 SamplePanorama(const HdrImage& image, const Vec3& direction) {
  const float u = 0.5f + std::atan2(direction.x, -direction.z) / (2 * kPi);
  const float v =
      std::acos(std::clamp(direction.y / glm::length(direction), -1.0f, 1.0f)) /
      kPi;
  const int width = static_cast<int>(image.width);
  // The left and right borders meet.
  const float shifted = u * static_cast<float>(width) - 0.5f;
  const float left = std::floor(shifted);
  const int column = (static_cast<int>(left) + width) % width;
  const Neighbors y = ClampedNeighbors(v, static_cast<int>(image.height));
  const auto pixel = [&](int px, int py) {
    return glm::min(image.pixels[static_cast<size_t>(py) * image.width +
                                 static_cast<size_t>(px)],
                    kMaxLight);
  };
  const auto row = [&](int py) {
    return glm::mix(pixel(column, py), pixel((column + 1) % width, py),
                    shifted - left);
  };
  return glm::mix(row(y.first), row(y.second), y.weight);
}

// One level of a cube map.
struct Level {
  uint32_t size = 0;
  std::vector<Vec3> pixels;  // All faces.

  const Vec3& At(uint32_t face, uint32_t x, uint32_t y) const {
    return pixels[(size_t{face} * size + y) * size + x];
  }
};

// Makes a level by calling `color(face, x, y)` for each pixel.
template <typename Function>
Level MakeLevel(uint32_t size, const Function& color) {
  Level level{.size = size, .pixels = {}};
  level.pixels.reserve(size_t{6} * size * size);
  for (uint32_t face = 0; face < 6; ++face) {
    for (uint32_t y = 0; y < size; ++y) {
      for (uint32_t x = 0; x < size; ++x) {
        level.pixels.push_back(color(face, x, y));
      }
    }
  }
  return level;
}

Vec3 PixelDirection(uint32_t face, uint32_t x, uint32_t y, uint32_t size) {
  const float scale = 1.0f / static_cast<float>(size);
  return CubeDirection(face, (static_cast<float>(x) + 0.5f) * scale,
                       (static_cast<float>(y) + 0.5f) * scale);
}

Level LevelFromPanorama(const HdrImage& image, uint32_t size) {
  // Enough samples per pixel to touch every pixel of the image.
  const uint32_t samples = 2 * ((image.width + 4 * size - 1) / (4 * size));
  return MakeLevel(size, [&](uint32_t face, uint32_t x, uint32_t y) {
    Vec3 sum(0);
    for (uint32_t j = 0; j < samples; ++j) {
      for (uint32_t i = 0; i < samples; ++i) {
        sum += SamplePanorama(
            image, PixelDirection(face, x * samples + i, y * samples + j,
                                  size * samples));
      }
    }
    return sum / static_cast<float>(samples * samples);
  });
}

// All levels down to 1x1.
std::vector<Level> MakeChain(Level first) {
  std::vector<Level> chain;
  chain.push_back(std::move(first));
  while (chain.back().size > 1) {
    const Level& last = chain.back();
    Level next = MakeLevel(last.size / 2, [&](uint32_t face, uint32_t x,
                                              uint32_t y) {
      return (last.At(face, 2 * x, 2 * y) + last.At(face, 2 * x + 1, 2 * y) +
              last.At(face, 2 * x, 2 * y + 1) +
              last.At(face, 2 * x + 1, 2 * y + 1)) *
             0.25f;
    });
    chain.push_back(std::move(next));
  }
  return chain;
}

// The inverse of CubeDirection.
struct CubePoint {
  uint32_t face = 0;
  float s = 0;
  float t = 0;
};

CubePoint PointOf(const Vec3& d) {
  const Vec3 size = glm::abs(d);
  const auto point = [](uint32_t face, float u, float v, float major) {
    return CubePoint{
        .face = face, .s = (u / major + 1) * 0.5f, .t = (v / major + 1) * 0.5f};
  };
  if (size.x >= size.y && size.x >= size.z) {
    return d.x > 0 ? point(0, -d.z, -d.y, size.x) : point(1, d.z, -d.y, size.x);
  }
  if (size.y >= size.z) {
    return d.y > 0 ? point(2, d.x, d.z, size.y) : point(3, d.x, -d.z, size.y);
  }
  return d.z > 0 ? point(4, d.x, -d.y, size.z) : point(5, -d.x, -d.y, size.z);
}

Vec3 SampleLevel(const Level& level, const CubePoint& point) {
  const int size = static_cast<int>(level.size);
  const Neighbors x = ClampedNeighbors(point.s, size);
  const Neighbors y = ClampedNeighbors(point.t, size);
  const auto row = [&](int py) {
    const auto pixel = [&](int px) {
      return level.At(point.face, static_cast<uint32_t>(px),
                      static_cast<uint32_t>(py));
    };
    return glm::mix(pixel(x.first), pixel(x.second), x.weight);
  };
  return glm::mix(row(y.first), row(y.second), y.weight);
}

Vec3 SampleChain(const std::vector<Level>& chain, const Vec3& direction,
                 float lod) {
  const CubePoint point = PointOf(direction);
  const Neighbors level =
      ClampedNeighbors((lod + 0.5f) / static_cast<float>(chain.size()),
                       static_cast<int>(chain.size()));
  return glm::mix(SampleLevel(chain[static_cast<size_t>(level.first)], point),
                  SampleLevel(chain[static_cast<size_t>(level.second)], point),
                  level.weight);
}

// ---- Diffuse light --------------------------------------------------------

// The part of all directions that a pixel covers, as a solid angle.
float SolidAngle(uint32_t x, uint32_t y, uint32_t size) {
  const auto corner = [&](uint32_t cx, uint32_t cy) {
    const float u =
        static_cast<float>(cx) / static_cast<float>(size) * 2.0f - 1.0f;
    const float v =
        static_cast<float>(cy) / static_cast<float>(size) * 2.0f - 1.0f;
    return std::atan2(u * v, std::sqrt(u * u + v * v + 1));
  };
  return corner(x + 1, y + 1) - corner(x, y + 1) - corner(x + 1, y) +
         corner(x, y);
}

// Projects the light onto spherical harmonics and blurs it as a matte surface
// does. See Ramamoorthi and Hanrahan, "An Efficient Representation for
// Irradiance Environment Maps", 2001.
std::array<Vec3, 9> ProjectDiffuse(const Level& level) {
  std::array<Vec3, 9> sums = {};
  for (uint32_t face = 0; face < 6; ++face) {
    for (uint32_t y = 0; y < level.size; ++y) {
      for (uint32_t x = 0; x < level.size; ++x) {
        const Vec3 d = glm::normalize(PixelDirection(face, x, y, level.size));
        const Vec3 light = level.At(face, x, y) * SolidAngle(x, y, level.size);
        // The terms of DiffuseLight.
        const std::array<float, 9> basis = {1,
                                            d.y,
                                            d.z,
                                            d.x,
                                            d.x * d.y,
                                            d.y * d.z,
                                            3 * d.z * d.z - 1,
                                            d.x * d.z,
                                            d.x * d.x - d.y * d.y};
        for (size_t i = 0; i < sums.size(); ++i) sums[i] += light * basis[i];
      }
    }
  }
  // The squares of the factors that normalize each term, times the blur of its
  // band: 1, 2/3 and 1/4.
  constexpr float kBand1 = 3 / (4 * kPi) * 2 / 3;
  constexpr float kBand2 = 15 / (4 * kPi) / 4;
  constexpr std::array<float, 9> kFactors = {1 / (4 * kPi), kBand1, kBand1,
                                             kBand1,        kBand2, kBand2,
                                             kBand2 / 12,   kBand2, kBand2 / 4};
  for (size_t i = 0; i < sums.size(); ++i) sums[i] *= kFactors[i];
  return sums;
}

// ---- Specular light -------------------------------------------------------

// A direction around +Z from which light is reflected towards +Z.
struct Sample {
  Vec3 direction;
  float weight = 0;
  float lod = 0;  // Which level of the sky has pixels of a suitable size.
};

// The bits of `value` in reverse order, as a fraction.
float RadicalInverse(uint32_t value) {
  uint32_t result = 0;
  for (int bit = 0; bit < 32; ++bit) {
    result = result << 1 | (value & 1);
    value >>= 1;
  }
  return static_cast<float>(result) * 0x1p-32f;
}

// Directions distributed like the reflections of the GGX model. Assumes that
// the surface is seen from straight above, as usual for such maps. See Karis,
// "Real Shading in Unreal Engine 4", 2013.
std::vector<Sample> SpecularSamples(float roughness, uint32_t sky_size) {
  // With a small and bright sun, a fourth of the samples would give errors of
  // up to 20%. One level blurrier than the area of a sample hides the gaps
  // between them. Both were chosen by comparing with an exact solution, as the
  // test does.
  constexpr uint32_t kCount = 2048;
  constexpr float kLodBias = 1;
  const float alpha2 = roughness * roughness * roughness * roughness;
  const float pixel_angle =
      4 * kPi / (6.0f * static_cast<float>(sky_size * sky_size));
  std::vector<Sample> samples;
  float weight_sum = 0;
  for (uint32_t i = 0; i < kCount; ++i) {
    const float u = (static_cast<float>(i) + 0.5f) / kCount;
    const float phi = 2 * kPi * RadicalInverse(i);
    const float cos2 = (1 - u) / (1 + (alpha2 - 1) * u);
    const float cos = std::sqrt(cos2);
    const float sin = std::sqrt(1 - cos2);
    const Vec3 half(sin * std::cos(phi), sin * std::sin(phi), cos);
    const Vec3 direction = half * (2 * cos) - Vec3(0, 0, 1);
    if (direction.z <= 0) continue;
    const float base = cos2 * (alpha2 - 1) + 1;
    const float density = alpha2 / (kPi * base * base) / 4;
    // Where samples are far apart, each stands for a larger area. Without this,
    // a small sun would give bright dots.
    const float sample_angle = 1 / (density * kCount);
    samples.push_back(
        {.direction = direction,
         .weight = direction.z,
         .lod = std::max(
             0.5f * std::log2(sample_angle / pixel_angle) + kLodBias, 0.0f)});
    weight_sum += direction.z;
  }
  for (Sample& sample : samples) sample.weight /= weight_sum;
  return samples;
}

Level FilterSpecular(const std::vector<Level>& sky, uint32_t size,
                     float roughness) {
  const std::vector<Sample> samples =
      SpecularSamples(roughness, sky.front().size);
  return MakeLevel(size, [&](uint32_t face, uint32_t x, uint32_t y) {
    const Vec3 normal = glm::normalize(PixelDirection(face, x, y, size));
    const Vec3 up = std::abs(normal.y) < 0.9f ? Vec3(0, 1, 0) : Vec3(1, 0, 0);
    const Vec3 tangent = glm::normalize(glm::cross(up, normal));
    const Vec3 bitangent = glm::cross(normal, tangent);
    Vec3 sum(0);
    for (const Sample& sample : samples) {
      const Vec3 direction = tangent * sample.direction.x +
                             bitangent * sample.direction.y +
                             normal * sample.direction.z;
      sum += SampleChain(sky, direction, sample.lod) * sample.weight;
    }
    return sum;
  });
}

// ---------------------------------------------------------------------------

// Whether a fifth of the light comes from places that are a hundred times
// brighter than the average. These cover less than a hundredth of the sky.
bool HasSun(const Level& level) {
  double total = 0;
  double area = 0;
  const auto for_each = [&](const auto& visit) {
    for (uint32_t face = 0; face < 6; ++face) {
      for (uint32_t y = 0; y < level.size; ++y) {
        for (uint32_t x = 0; x < level.size; ++x) {
          visit(Luminance(level.At(face, x, y)), SolidAngle(x, y, level.size));
        }
      }
    }
  };
  for_each([&](float light, float angle) {
    total += double{light} * angle;
    area += angle;
  });
  const double limit = 100 * total / area;
  double bright = 0;
  for_each([&](float light, float angle) {
    if (light > limit) bright += double{light} * angle;
  });
  return bright > 0.2 * total;
}

std::string EncodeLevel(const Level& level) {
  constexpr float kMaxHalf = 65504;
  BinaryWriter writer;
  for (const Vec3& pixel : level.pixels) {
    writer.U64(glm::packHalf4x16(Vec4(glm::min(pixel, kMaxHalf), 1.0f)));
  }
  return writer.Take();
}

}  // namespace

BuiltEnvironment BuildEnvironment(const HdrImage& image, uint32_t max_size) {
  MO_CHECK(image.height > 0 && image.width == 2 * image.height &&
               image.pixels.size() == size_t{image.width} * image.height,
           "invalid panorama");
  MO_CHECK(std::has_single_bit(max_size) && max_size >= kMinCubeSize &&
               max_size <= kMaxCubeSize,
           "invalid size");
  // Four faces surround the horizon.
  const uint32_t size =
      std::clamp(std::bit_ceil(image.width / 4), kMinCubeSize, max_size);
  const std::vector<Level> sky = MakeChain(LevelFromPanorama(image, size));
  const auto level_with_size = [&](uint32_t wanted) -> const Level& {
    return sky[static_cast<size_t>(std::countr_zero(size) -
                                   std::countr_zero(wanted))];
  };

  BuiltEnvironment result;
  result.map.sky.size = size;
  for (const Level& level : sky) {
    result.map.sky.mips.push_back(EncodeLevel(level));
  }
  // More detail than this makes no difference for such soft light.
  result.map.diffuse = ProjectDiffuse(level_with_size(std::min(size, 128u)));
  const uint32_t specular_size = std::min(size, kMaxSpecularSize);
  result.map.specular.size = specular_size;
  // Perfect mirrors blur nothing.
  result.map.specular.mips.push_back(
      EncodeLevel(level_with_size(specular_size)));
  for (uint32_t i = 1; i < kSpecularLevels; ++i) {
    result.map.specular.mips.push_back(EncodeLevel(FilterSpecular(
        sky, specular_size >> i,
        static_cast<float>(i) / static_cast<float>(kSpecularLevels - 1))));
  }
  result.has_sun = HasSun(sky.front());
  return result;
}

}  // namespace moengine
