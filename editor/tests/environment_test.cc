#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <glm/gtc/packing.hpp>
#include <memory>
#include <numbers>
#include <string>

#include "moengine/assets/environment_map.h"
#include "moengine/editor/asset_meta.h"
#include "moengine/editor/asset_pipeline.h"
#include "moengine/editor/environment_builder.h"
#include "moengine/editor/environment_importer.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::Each;
using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::Lt;
using testing::SizeIs;

constexpr double kPi = std::numbers::pi;

// For tests that do not need exact reflections, which take long to calculate in
// debug builds.
constexpr uint32_t kFewSamples = 16;

// A panorama of `light(direction)`.
HdrImage MakePanorama(uint32_t height,
                      const std::function<Vec3(const Vec3&)>& light) {
  HdrImage image{.width = 2 * height, .height = height, .pixels = {}};
  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < 2 * height; ++x) {
      const double angle = kPi * (y + 0.5) / height;
      const double turn = kPi * (x + 0.5) / height - kPi;
      image.pixels.push_back(
          light({std::sin(angle) * std::sin(turn), std::cos(angle),
                 -std::sin(angle) * std::cos(turn)}));
    }
  }
  return image;
}

Vec3 PixelOf(const CubeMap& cube, uint32_t level, uint32_t face, uint32_t x,
             uint32_t y) {
  const size_t size = cube.size >> level;
  uint64_t packed = 0;
  std::memcpy(&packed,
              cube.mips[level].data() + ((face * size + y) * size + x) * 8, 8);
  return Vec3(glm::unpackHalf4x16(packed));
}

void ExpectNear(const Vec3& actual, const Vec3& expected, float tolerance) {
  for (int i = 0; i < 3; ++i) {
    EXPECT_NEAR(actual[i], expected[i], tolerance) << "channel " << i;
  }
}

TEST(BuildEnvironmentTest, KeepsConstantLight) {
  const Vec3 light(0.5f, 1, 20);
  const BuiltEnvironment built = BuildEnvironment(
      MakePanorama(16, [&](const Vec3&) { return light; }), 1024, kFewSamples);
  EXPECT_FALSE(built.has_sun);
  EXPECT_EQ(built.map.sky.size, 32);
  EXPECT_THAT(built.map.sky.mips, SizeIs(6));
  ASSERT_THAT(built.map.specular.mips, SizeIs(6));
  for (const Vec3& normal : {Vec3(0, 1, 0), Vec3(0.6f, 0, -0.8f)}) {
    ExpectNear(DiffuseLight(built.map.diffuse, normal) / light, Vec3(1), 1e-3f);
  }
  for (uint32_t level = 0; level < 6; ++level) {
    for (uint32_t face = 0; face < 6; ++face) {
      ExpectNear(PixelOf(built.map.sky, level, face, 0, 0) / light, Vec3(1),
                 2e-3f);
      ExpectNear(PixelOf(built.map.specular, level, face, 0, 0) / light,
                 Vec3(1), 2e-3f);
    }
  }
}

TEST(BuildEnvironmentTest, ShowsEachDirectionInItsPlace) {
  // Each direction has its own color.
  const BuiltEnvironment built = BuildEnvironment(
      MakePanorama(256, [](const Vec3& d) { return d * 0.5f + 0.5f; }), 32,
      kFewSamples);
  EXPECT_EQ(built.map.sky.size, 32);
  for (uint32_t face = 0; face < 6; ++face) {
    for (const uint32_t x : {0u, 10u, 31u}) {
      for (const uint32_t y : {0u, 17u, 31u}) {
        const Vec3 direction = glm::normalize(
            CubeDirection(face, (static_cast<float>(x) + 0.5f) / 32,
                          (static_cast<float>(y) + 0.5f) / 32));
        ExpectNear(PixelOf(built.map.sky, 0, face, x, y),
                   direction * 0.5f + 0.5f, 0.01f);
      }
    }
  }
}

TEST(BuildEnvironmentTest, DiffuseLightMatchesTheExactSolution) {
  // Light from above only: a surface tilted by the angle a gets (1 + cos a)
  // / 2.
  const auto above = BuildEnvironment(
      MakePanorama(64,
                   [](const Vec3& d) { return Vec3(d.y > 0 ? 1.0f : 0.0f); }),
      32, kFewSamples);
  for (const float y : {-1.0f, -0.6f, 0.0f, 0.8f, 1.0f}) {
    const Vec3 normal(std::sqrt(1 - y * y), y, 0);
    ExpectNear(DiffuseLight(above.map.diffuse, normal), Vec3((1 + y) / 2),
               0.01f);
  }
  // The other terms, one per channel: light like xy becomes a quarter of it.
  const auto light = [](const Vec3& d) {
    return Vec3(d.x * d.y, d.y * d.z, d.x * d.z) + 1.0f;
  };
  const auto squares = [](const Vec3& d) {
    return Vec3(3 * d.z * d.z - 1, d.x * d.x - d.y * d.y, d.x) + 1.0f;
  };
  const Vec3 n = glm::normalize(Vec3(1, 2, -3));
  ExpectNear(
      DiffuseLight(BuildEnvironment(MakePanorama(64, light), 32, kFewSamples)
                       .map.diffuse,
                   n),
      (light(n) - 1.0f) / 4.0f + 1.0f, 0.002f);
  const Vec3 expected = (squares(n) - 1.0f) * Vec3(0.25f, 0.25f, 2.0f / 3);
  ExpectNear(
      DiffuseLight(BuildEnvironment(MakePanorama(64, squares), 32, kFewSamples)
                       .map.diffuse,
                   n),
      expected + 1.0f, 0.002f);
}

TEST(BuildEnvironmentTest, JoinsTheBordersOfThePanorama) {
  // Behind the viewer, this light changes quickly from left to right.
  const auto built = BuildEnvironment(
      MakePanorama(16, [](const Vec3& d) { return Vec3(1 + d.x); }), 32,
      kFewSamples);
  for (uint32_t x = 12; x < 20; ++x) {
    const Vec3 direction = glm::normalize(
        CubeDirection(4, (static_cast<float>(x) + 0.5f) / 32, 0.5f));
    EXPECT_NEAR(PixelOf(built.map.sky, 0, 4, x, 16).x, 1 + direction.x, 0.01f);
  }
}

// What a surface with this normal, seen from straight above, reflects according
// to the GGX model. Adds up all pixels of the panorama.
double ExactReflection(const HdrImage& image, const Vec3& normal,
                       double roughness) {
  const double alpha2 = std::pow(roughness, 4);
  double sum = 0;
  double weights = 0;
  for (uint32_t y = 0; y < image.height; ++y) {
    const double angle = kPi * (y + 0.5) / image.height;
    for (uint32_t x = 0; x < image.width; ++x) {
      const double turn = kPi * (x + 0.5) / image.height - kPi;
      const Vec3 light(std::sin(angle) * std::sin(turn), std::cos(angle),
                       -std::sin(angle) * std::cos(turn));
      const double cos = glm::dot(light, normal);
      if (cos <= 0) continue;
      const double half = glm::dot(glm::normalize(light + normal), normal);
      const double base = half * half * (alpha2 - 1) + 1;
      const double weight = cos / (base * base) * std::sin(angle);
      sum += weight * image.pixels[size_t{y} * image.width + x].x;
      weights += weight;
    }
  }
  return sum / weights;
}

// The largest relative error of the reflections in each blurred level.
std::array<double, 5> ReflectionErrors(const HdrImage& image,
                                       const CubeMap& specular) {
  std::array<double, 5> errors = {};
  for (uint32_t level = 1; level < 6; ++level) {
    const uint32_t size = specular.size >> level;
    for (uint32_t face = 0; face < 6; ++face) {
      for (const uint32_t x : {0u, size / 2}) {
        for (const uint32_t y : {0u, size - 1}) {
          const float scale = 1 / static_cast<float>(size);
          const Vec3 normal = glm::normalize(
              CubeDirection(face, (static_cast<float>(x) + 0.5f) * scale,
                            (static_cast<float>(y) + 0.5f) * scale));
          const double exact = ExactReflection(image, normal, level / 5.0);
          const double actual = PixelOf(specular, level, face, x, y).x;
          errors[level - 1] =
              std::max(errors[level - 1], std::abs(actual / exact - 1));
        }
      }
    }
  }
  return errors;
}

float SmoothSky(const Vec3& d) { return 2 + d.x + 0.5f * d.y - 0.3f * d.z; }

TEST(BuildEnvironmentTest, ReflectsASmoothSkyExactly) {
  const HdrImage image =
      MakePanorama(64, [](const Vec3& d) { return Vec3(SmoothSky(d)); });
  const BuiltEnvironment built = BuildEnvironment(image, 32, 64);
  EXPECT_FALSE(built.has_sun);
  EXPECT_THAT(ReflectionErrors(image, built.map.specular), Each(Lt(0.02)));
}

TEST(BuildEnvironmentTest, ReflectsASmallSunWithoutBrightDots) {
  // Dots appear if the samples miss the sun, or count it too much.
  const Vec3 sun = glm::normalize(Vec3(1, 0.8f, 0.6f));
  const HdrImage image = MakePanorama(64, [&](const Vec3& d) {
    return Vec3(glm::dot(d, sun) > 0.999f ? 5'000 : SmoothSky(d));
  });
  const BuiltEnvironment built = BuildEnvironment(image, 32);
  EXPECT_TRUE(built.has_sun);
  // The first two still show the edge of the sun, which has few pixels here.
  EXPECT_THAT(ReflectionErrors(image, built.map.specular),
              ElementsAre(Lt(0.35), Lt(0.1), Lt(0.05), Lt(0.05), Lt(0.05)));
  // Fewer samples have to be blurrier, or they would miss the sun.
  const BuiltEnvironment coarse = BuildEnvironment(image, 32, 16);
  EXPECT_THAT(ReflectionErrors(image, coarse.map.specular), Each(Lt(1.0)));
}

TEST(BuildEnvironmentTest, LimitsExtremeLight) {
  const auto built = BuildEnvironment(
      MakePanorama(16, [](const Vec3&) { return Vec3(1e38f); }), 32,
      kFewSamples);
  EXPECT_EQ(PixelOf(built.map.sky, 0, 0, 0, 0), Vec3(65504));
  EXPECT_EQ(PixelOf(built.map.specular, 5, 0, 0, 0), Vec3(65504));
  EXPECT_TRUE(std::isfinite(DiffuseLight(built.map.diffuse, {0, 1, 0}).x));
}

// A plain Radiance file with one color.
std::string MakeHdr(uint32_t width, uint32_t height) {
  std::string file = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y " +
                     std::to_string(height) + " +X " + std::to_string(width) +
                     "\n";
  for (uint32_t i = 0; i < width * height; ++i) file += "\x80\x40\x20\x81";
  return file;
}

TEST(EnvironmentImporterTest, ImportsThroughThePipeline) {
  const TempDir dir;
  const FileSystem files = *FileSystem::Open(dir.path());
  ASSERT_EQ(files.WriteFile("assets/sky.hdr", MakeHdr(256, 128)), OkStatus());
  // Not a power of two.
  const auto meta =
      WriteAssetMeta({.id = AssetId::Random(), .settings = {{"max_size", 33}}});
  ASSERT_EQ(meta.status(), OkStatus());
  ASSERT_EQ(files.WriteFile("assets/sky.hdr.meta", *meta), OkStatus());
  AssetPipeline pipeline(files);
  pipeline.AddImporter(std::make_unique<EnvironmentImporter>());
  const auto report = pipeline.Refresh();
  ASSERT_EQ(report.status(), OkStatus());
  EXPECT_THAT(report->problems, IsEmpty());
  ASSERT_THAT(pipeline.List(), SizeIs(1));
  EXPECT_EQ(pipeline.List()[0]->type, AssetType::kEnvironment);
  const auto map = DecodeEnvironmentMap(*pipeline.Load(pipeline.List()[0]->id));
  ASSERT_EQ(map.status(), OkStatus());
  EXPECT_EQ(map->sky.size, 32);
  ExpectNear(PixelOf(map->sky, 0, 0, 0, 0), Vec3(1, 0.5f, 0.25f), 1e-3f);
}

TEST(EnvironmentImporterTest, ExplainsErrors) {
  const TempDir dir;
  const FileSystem files = *FileSystem::Open(dir.path());
  const auto error = [&](const std::string& source, const Json& settings) {
    ImportContext context(files, AssetId::Random(), "assets/a.hdr", source,
                          settings);
    return EnvironmentImporter().Import(context).status().ToString();
  };
  EXPECT_THAT(error(MakeHdr(4, 4), Json::object()), HasSubstr("4 x 4"));
  EXPECT_THAT(error("x", Json::object()), HasSubstr("not a Radiance"));
  EXPECT_THAT(error(MakeHdr(4, 2), {{"max_size", 16}}), HasSubstr("settings"));
}

}  // namespace
}  // namespace moengine
