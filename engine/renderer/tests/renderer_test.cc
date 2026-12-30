#include "moengine/renderer/renderer.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <glm/gtc/packing.hpp>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "image.h"
#include "moengine/assets/environment_map.h"
#include "moengine/assets/material.h"
#include "moengine/assets/mesh.h"
#include "moengine/assets/texture.h"
#include "test_gpu.h"

namespace moengine {
namespace {

using testing::HasSubstr;

constexpr float kPi = std::numbers::pi_v<float>;
constexpr uint32_t kSize = 64;

// One unit wide and high, facing +Z.
Mesh Quad() {
  Mesh mesh;
  for (const Vec2 corner : {Vec2(0, 0), Vec2(1, 0), Vec2(1, 1), Vec2(0, 1)}) {
    mesh.vertices.push_back({.position = Vec3(corner - 0.5f, 0),
                             .uv = {Vec2(corner.x, 1 - corner.y), Vec2(0)}});
  }
  mesh.indices = {0, 1, 2, 0, 2, 3};
  mesh.submeshes = {{.index_count = 6}};
  return mesh;
}

// With a radius of 0.5.
Mesh Sphere() {
  constexpr uint32_t kRings = 32;
  constexpr uint32_t kSegments = 64;
  Mesh mesh;
  for (uint32_t ring = 0; ring <= kRings; ++ring) {
    for (uint32_t segment = 0; segment <= kSegments; ++segment) {
      const Vec2 uv(static_cast<float>(segment) / kSegments,
                    static_cast<float>(ring) / kRings);
      const float theta = uv.y * kPi;
      const float phi = uv.x * 2 * kPi;
      const Vec3 normal(std::sin(theta) * std::sin(phi), std::cos(theta),
                        std::sin(theta) * std::cos(phi));
      mesh.vertices.push_back(
          {.position = normal * 0.5f,
           .normal = normal,
           .tangent = Vec4(std::cos(phi), 0, -std::sin(phi), 1),
           .uv = {uv, uv}});
      if (ring == kRings || segment == kSegments) continue;
      const uint32_t i = ring * (kSegments + 1) + segment;
      const uint32_t below = i + kSegments + 1;
      for (const uint32_t index : {i, below, below + 1, i, below + 1, i + 1}) {
        mesh.indices.push_back(index);
      }
    }
  }
  mesh.submeshes = {
      {.index_count = static_cast<uint32_t>(mesh.indices.size())}};
  return mesh;
}

EnvironmentMap MakeEnvironment(
    const std::function<Vec3(const Vec3& direction)>& light) {
  const auto fill = [&](uint32_t levels) {
    CubeMap cube{.size = kMinCubeSize, .mips = {}};
    for (uint32_t level = 0; level < levels; ++level) {
      const uint32_t size = MipSize(cube.size, level);
      std::string& pixels = cube.mips.emplace_back();
      for (uint32_t i = 0; i < 6 * size * size; ++i) {
        const float scale = 1 / static_cast<float>(size);
        const Vec3 direction = glm::normalize(CubeDirection(
            i / (size * size), (static_cast<float>(i % size) + 0.5f) * scale,
            (static_cast<float>(i / size % size) + 0.5f) * scale));
        const uint64_t pixel = glm::packHalf4x16(Vec4(light(direction), 1));
        pixels.append(reinterpret_cast<const char*>(&pixel), sizeof(pixel));
      }
    }
    return cube;
  };
  return {.sky = fill(FullMipCount(kMinCubeSize, kMinCubeSize)),
          .specular = fill(kSpecularLevels)};
}

// One unit wide.
Mesh Box() {
  Mesh box;
  for (int side = 0; side < 6; ++side) {
    const Mat3 turn(QuatFromEulerDegrees(
        side < 4 ? Vec3(0, static_cast<float>(side) * 90, 0)
                 : Vec3(side == 4 ? 90 : -90, 0, 0)));
    const auto first = static_cast<uint32_t>(box.vertices.size());
    const Mesh quad = Quad();
    for (Vertex vertex : quad.vertices) {
      vertex.position = turn * (vertex.position + Vec3(0, 0, 0.5f));
      vertex.normal = turn * vertex.normal;
      vertex.tangent = Vec4(turn * Vec3(vertex.tangent), vertex.tangent.w);
      box.vertices.push_back(vertex);
    }
    for (const uint32_t index : quad.indices) {
      box.indices.push_back(first + index);
    }
  }
  box.submeshes.push_back(
      {.index_count = static_cast<uint32_t>(box.indices.size()),
       .bounds = {.min = Vec3(-0.5f), .max = Vec3(0.5f)}});
  return box;
}

class RendererTest : public testing::Test {
 protected:
  void SetUp() override {
    RegisterMaterialTypes(types_);
    logger_.AddSink(std::make_shared<ConsoleLogSink>());
    logger_.AddSink(log_);
    StatusOr<std::unique_ptr<Renderer>> renderer = Create(true);
    MO_SKIP_WITHOUT_GPU(renderer.status());
    renderer_ = *std::move(renderer);

    quad_ = Add(EncodeMesh(Quad()));
    sphere_ = Add(EncodeMesh(Sphere()));
    box_ = Add(EncodeMesh(Box()));
    EnvironmentMap white = MakeEnvironment([](const Vec3&) { return Vec3(1); });
    white.diffuse[0] = Vec3(1);
    white_ = Add(EncodeEnvironmentMap(white));

    // Two units high. Colors stay as they are.
    scene_.camera =
        RenderCamera{.view_from_world = ComposeTrs({.position = {0, 0, -5}}),
                     .settings = {.projection = Projection::kOrthographic,
                                  .ortho_size = 1,
                                  .tonemapper = Tonemapper::kNone}};
    scene_.environment = {.intensity = 0, .sky_visible = false};
  }
  void TearDown() override {
    if (renderer_) {
      EXPECT_EQ(renderer_->problem_count(), 0);
    }
  }

  StatusOr<std::unique_ptr<Renderer>> Create(bool antialiasing) {
    return CreateTestRenderer(
        {.logger = &logger_,
         .load_asset = [this](const AssetId& id) -> StatusOr<std::string> {
           ++loads_[id];
           const auto it = files_.find(id);
           if (it != files_.end()) return it->second;
           return Status(StatusCode::kNotFound, "no such asset");
         },
         .antialiasing = antialiasing,
         .enable_validation = true});
  }

  AssetId Add(std::string file) {
    const AssetId id = AssetId::Random();
    files_[id] = std::move(file);
    return id;
  }
  AssetId Add(const Material& material) {
    StatusOr<std::string> file = EncodeMaterial(types_, material);
    EXPECT_EQ(file.status(), OkStatus());
    return Add(*std::move(file));
  }
  // Pixels from the top left, with one level.
  TextureSlot AddTexture(uint32_t width,
                         const std::vector<std::array<uint8_t, 4>>& pixels,
                         TextureFormat format = TextureFormat::kRgba8) {
    std::string bytes;
    for (const auto& pixel : pixels) {
      for (const uint8_t byte : pixel) bytes += static_cast<char>(byte);
    }
    TextureSlot slot;
    slot.texture.id = Add(
        EncodeTexture({.format = format,
                       .width = width,
                       .height = static_cast<uint32_t>(pixels.size()) / width,
                       .mips = {std::move(bytes)}}));
    slot.filter = TextureFilter::kNearest;
    return slot;
  }

  RenderObject& AddObject(const AssetId& mesh, const AssetId& material,
                          const Trs& transform = {.scale = Vec3(2)}) {
    return scene_.objects.emplace_back(
        RenderObject{.mesh = mesh,
                     .materials = {material},
                     .world_from_object = ComposeTrs(transform)});
  }

  Image Render(uint32_t size = kSize) {
    StatusOr<RenderedImage> image = renderer_->RenderImage(scene_, size, size);
    EXPECT_EQ(image.status(), OkStatus());
    if (!image.ok()) return {};
    return {.width = static_cast<int>(size),
            .height = static_cast<int>(size),
            .pixels = std::move(image->pixels)};
  }

  // Compares the pixel at `x` and `y`, from 0 to 1, with a linear color.
  static void ExpectColor(const Image& image, float x, float y,
                          const Vec3& expected, int tolerance = 1) {
    const auto pixel =
        image.at(static_cast<int>(x * kSize), static_cast<int>(y * kSize));
    for (int i = 0; i < 3; ++i) {
      const float value =
          SrgbFromLinear(std::clamp(expected[i], 0.0f, 1.0f)) * 255;
      EXPECT_NEAR(pixel[static_cast<size_t>(i)], value,
                  static_cast<float>(tolerance) + 0.5f)
          << "channel " << i << " at " << x << ", " << y;
    }
  }
  static void ExpectCenter(const Image& image, const Vec3& expected) {
    ExpectColor(image, 0.5f, 0.5f, expected);
  }

  Material Unlit(const Vec3& color, float alpha = 1) {
    return {
        .base_color = {.r = color.r, .g = color.g, .b = color.b, .a = alpha},
        .unlit = true};
  }

  TypeRegistry types_;
  std::shared_ptr<MemoryLogSink> log_ = std::make_shared<MemoryLogSink>(100);
  Logger logger_;
  std::map<AssetId, std::string> files_;
  std::map<AssetId, int> loads_;
  std::unique_ptr<Renderer> renderer_;
  RenderScene scene_;
  AssetId quad_;
  AssetId sphere_;
  AssetId box_;
  AssetId white_;
};

TEST_F(RendererTest, MeasuresEachPass) {
  EXPECT_TRUE(renderer_->PassTimes().empty());
  AddObject(box_, Add(Material{}));
  const auto names = [&] {
    Render();
    std::vector<std::string> result;
    for (const PassTime& pass : renderer_->PassTimes()) {
      EXPECT_GE(pass.milliseconds, 0) << pass.name;
      EXPECT_LT(pass.milliseconds, 60'000) << pass.name;
      result.push_back(pass.name);
    }
    return result;
  };
  EXPECT_THAT(names(),
              testing::ElementsAre("Depth and normals", "Scene", "Tonemap"));
  scene_.environment.intensity = 1;
  scene_.directional_lights = {{.illuminance = Vec3(1)}};
  scene_.local_lights = {{.position = {0, 0, 3},
                          .intensity = Vec3(1),
                          .range = 9,
                          .cast_shadows = true}};
  // More often than there are frames to measure in.
  for (int i = 0; i < 10; ++i) {
    EXPECT_THAT(names(), testing::ElementsAre("Shadows", "Depth and normals",
                                              "Occlusion", "Scene", "Tonemap"));
  }
  float total = 0;
  for (const PassTime& pass : renderer_->PassTimes()) {
    total += pass.milliseconds;
  }
  const StatusOr<std::unique_ptr<GraphicsDevice>> device =
      CreateTestDevice({.logger = &logger_});
  ASSERT_EQ(device.status(), OkStatus());
  // This GPU, that of virtual Macs in CI, has no counters for time.
  if ((*device)->adapter_name() == "Apple Paravirtual device") {
    EXPECT_EQ(total, 0);
  } else {
    EXPECT_GT(total, 0);
  }
}

TEST_F(RendererTest, WhiteFurnace) {
  // In even light from everywhere, a white object cannot be told from the sky.
  scene_.environment = {.hdri = {.id = white_, .path = ""}, .intensity = 0.5f};
  scene_.camera->settings.projection = Projection::kPerspective;
  scene_.camera->settings.fov = 0.5f;
  for (const float metallic : {0.0f, 0.5f, 1.0f}) {
    for (const float roughness : {0.0f, 0.3f, 0.6f, 1.0f}) {
      scene_.objects.clear();
      AddObject(sphere_, Add({.metallic = metallic, .roughness = roughness}));
      const Image image = Render();
      int lowest = 255;
      int highest = 0;
      for (const auto& pixel : image.pixels) {
        for (size_t i = 0; i < 3; ++i) {
          lowest = std::min<int>(lowest, pixel[i]);
          highest = std::max<int>(highest, pixel[i]);
        }
      }
      EXPECT_GE(lowest, 187) << metallic << ", " << roughness;
      EXPECT_LE(highest, 189) << metallic << ", " << roughness;
    }
  }
}

TEST_F(RendererTest, DirectionalLightMatchesTheFormula) {
  AddObject(quad_, Add({.base_color = {.r = 0.5f, .g = 0.2f, .b = 0.8f}}));
  scene_.directional_lights = {
      {.direction = {0, 0, -1}, .illuminance = Vec3(3)}};
  // Light, view and normal are the same, and the roughness is 1.
  const float specular = 0.04f / (4 * kPi);
  const Vec3 color = Vec3(0.5f, 0.2f, 0.8f) * 0.96f / kPi + specular;
  ExpectCenter(Render(), color * 3.0f);

  scene_.camera->settings.exposure = -1;
  ExpectCenter(Render(), color * 1.5f);

  scene_.directional_lights[0].direction = {0, 0, 1};  // From behind.
  ExpectCenter(Render(), Vec3(0));
}

TEST_F(RendererTest, LocalLightsFallOff) {
  AddObject(quad_, Add(Material{}));
  const Vec3 reflected((0.96f + 0.04f / 4) / kPi);
  RenderLocalLight light{
      .position = {0, 0, 2}, .intensity = Vec3(4), .range = 1000};
  scene_.local_lights = {light};
  ExpectCenter(Render(), reflected);  // 4 / 2^2

  scene_.local_lights[0].range = 2.5f;
  const float window = 1 - std::pow(2 / 2.5f, 4.0f);
  ExpectCenter(Render(), reflected * window * window);
  scene_.local_lights[0].range = 1.9f;
  ExpectCenter(Render(), Vec3(0));

  // 45 degrees wide on each side, so the edge is 1 unit from the center.
  light.position.z = 1;
  light.intensity = Vec3(1);
  light.is_spot = true;
  light.inner_angle = 0.4f;
  light.outer_angle = 0.7f;
  scene_.local_lights = {light};
  const Image image = Render();
  ExpectCenter(image, reflected);
  EXPECT_GT(image.at(56, 32)[0], 0);  // 0.65 rad
  EXPECT_LT(image.at(56, 32)[0], 60);
  EXPECT_EQ(image.at(61, 32)[0], 0);  // 0.75 rad
  scene_.local_lights[0].direction = {0, 0, 1};
  ExpectCenter(Render(), Vec3(0));

  // Without limits, lights add up.
  scene_.local_lights = {
      {.position = {0, 0, 2}, .intensity = Vec3(1, 0, 0), .range = 1000},
      {.position = {0, 0, 2}, .intensity = Vec3(0, 2, 0), .range = 1000}};
  ExpectCenter(Render(), reflected * Vec3(0.25f, 0.5f, 0));
}

TEST_F(RendererTest, PlacesTextures) {
  // Red, green / blue, white.
  Material material{.unlit = true};
  material.base_color_texture = AddTexture(2, {{255, 0, 0, 255},
                                               {0, 255, 0, 255},
                                               {0, 0, 255, 255},
                                               {255, 255, 255, 255}});
  AddObject(quad_, Add(material));
  Image image = Render();
  ExpectColor(image, 0.25f, 0.25f, {1, 0, 0});
  ExpectColor(image, 0.75f, 0.25f, {0, 1, 0});
  ExpectColor(image, 0.25f, 0.75f, {0, 0, 1});
  ExpectColor(image, 0.75f, 0.75f, {1, 1, 1});

  material.base_color_texture.offset = {0.5f, 0};
  scene_.objects[0].materials = {Add(material)};
  image = Render();
  ExpectColor(image, 0.25f, 0.25f, {0, 1, 0});
  ExpectColor(image, 0.75f, 0.25f, {1, 0, 0});  // Repeats.
  material.base_color_texture.wrap_u = TextureWrap::kClamp;
  scene_.objects[0].materials = {Add(material)};
  ExpectColor(Render(), 0.75f, 0.25f, {0, 1, 0});

  // The second set of coordinates is (0, 0) everywhere.
  material.base_color_texture.offset = {0, 0};
  material.base_color_texture.uv_set = 1;
  scene_.objects[0].materials = {Add(material)};
  ExpectColor(Render(), 0.75f, 0.75f, {1, 0, 0});

  // (u, v) becomes (v, -u) with this rotation.
  material.base_color_texture.uv_set = 0;
  material.base_color_texture.wrap_u = TextureWrap::kRepeat;
  material.base_color_texture.rotation = kPi / 2;
  scene_.objects[0].materials = {Add(material)};
  image = Render();
  ExpectColor(image, 0.25f, 0.25f, {0, 0, 1});
  ExpectColor(image, 0.75f, 0.25f, {1, 0, 0});
}

TEST_F(RendererTest, ConvertsColorTextures) {
  Material material{.unlit = true};
  material.base_color_texture =
      AddTexture(1, {{188, 100, 20, 255}}, TextureFormat::kRgba8Srgb);
  AddObject(quad_, Add(material));
  const Image image = Render();
  EXPECT_NEAR(image.at(32, 32)[0], 188, 1);
  EXPECT_NEAR(image.at(32, 32)[1], 100, 1);
  EXPECT_NEAR(image.at(32, 32)[2], 20, 1);
}

TEST_F(RendererTest, UsesEveryMaterialTexture) {
  scene_.environment = {.hdri = {.id = white_, .path = ""},
                        .sky_visible = false};
  // Occlusion darkens light from the environment.
  Material material{.occlusion_strength = 0.5f};
  material.occlusion_texture = AddTexture(1, {{0, 255, 255, 255}});
  AddObject(quad_, Add(material));
  ExpectCenter(Render(), Vec3(0.5f));

  // Emission is added to it.
  scene_.environment.intensity = 0;
  material = {.emissive = {1, 0.5f, 0.25f}, .emissive_strength = 0.5f};
  material.emissive_texture = AddTexture(1, {{255, 0, 255, 255}});
  scene_.objects[0].materials = {Add(material)};
  ExpectCenter(Render(), {0.5f, 0, 0.125f});

  // A metal with a black base color reflects nothing at this angle.
  scene_.directional_lights = {
      {.direction = {0, 0, -1}, .illuminance = Vec3(3)}};
  material = {.base_color = {.r = 0.5f, .g = 0.5f, .b = 0.5f}, .metallic = 1};
  material.metallic_roughness_texture = AddTexture(1, {{0, 255, 0, 255}});
  scene_.objects[0].materials = {Add(material)};  // The texture says 0.
  ExpectCenter(Render(), Vec3((0.5f * 0.96f + 0.04f / 4) / kPi * 3));
}

TEST_F(RendererTest, NormalMapsTiltTheSurface) {
  scene_.directional_lights = {
      {.direction = {0, 0, -1}, .illuminance = Vec3(kPi)}};
  // Tilted by 60 degrees to the right, along the tangent.
  Material material;
  const float sine = std::sqrt(0.75f);
  const auto byte = [](float value) {
    return static_cast<uint8_t>(std::lround((value * 0.5f + 0.5f) * 255));
  };
  material.normal_texture =
      AddTexture(1, {{byte(sine), byte(0), byte(0.5f), 255}});
  AddObject(quad_, Add(material));
  const auto brightness = [&](const Vec3& from) {
    scene_.directional_lights[0].direction = -glm::normalize(from);
    return Render().at(32, 32)[0];
  };
  const int ahead = brightness({0, 0, 1});
  // Half the light, seen at an angle.
  EXPECT_NEAR(ahead, SrgbFromLinear(0.49f) * 255, 6);
  EXPECT_GT(brightness({sine, 0, 0.5f}), ahead + 30);
  EXPECT_EQ(brightness({-sine, 0, 0.5f}), 0);

  // Mirroring the object also mirrors the tilt.
  scene_.objects[0].world_from_object = ComposeTrs({.scale = {-2, 2, 2}});
  EXPECT_EQ(brightness({sine, 0, 0.5f}), 0);
  EXPECT_GT(brightness({-sine, 0, 0.5f}), ahead + 30);

  // Up in the texture is up on the surface, also when mirrored.
  material.normal_texture =
      AddTexture(1, {{byte(0), byte(sine), byte(0.5f), 255}});
  for (const float mirror : {1.0f, -1.0f}) {
    scene_.objects = {};
    AddObject(quad_, Add(material), {.scale = {mirror * 2, 2, 2}});
    EXPECT_GT(brightness({0, sine, 0.5f}), ahead + 30) << mirror;
    EXPECT_EQ(brightness({0, -sine, 0.5f}), 0) << mirror;
  }
}

TEST_F(RendererTest, NormalsFollowUnevenScale) {
  // A slope of 45 degrees, stretched to be steeper: from (1, 1) to (4, 1).
  Mesh mesh = Quad();
  for (Vertex& vertex : mesh.vertices) {
    vertex.position.z = -vertex.position.x;
    vertex.normal = glm::normalize(Vec3(1, 0, 1));
    vertex.tangent = Vec4(glm::normalize(Vec3(1, 0, -1)), 1);
  }
  AddObject(Add(EncodeMesh(mesh)), Add(Material{}), {.scale = {2, 2, 8}});
  const Vec3 normal = glm::normalize(Vec3(4, 0, 1));
  scene_.directional_lights = {
      {.direction = glm::normalize(Vec3(1, 0, -4)), .illuminance = Vec3(9)}};
  ExpectCenter(Render(), Vec3(0));  // Parallel to the surface.
  scene_.directional_lights[0].direction = -normal;
  EXPECT_GT(Render().at(32, 32)[0], 200);
}

TEST_F(RendererTest, ShowsFrontsOnly) {
  const AssetId one_side = Add(Unlit(Vec3(1)));
  Material both = Unlit(Vec3(1));
  both.double_sided = true;
  const Quat turned = QuatFromEulerDegrees({0, 180, 0});
  AddObject(quad_, one_side, {.scale = Vec3(2)});
  ExpectCenter(Render(), Vec3(1));
  scene_.objects[0].world_from_object =
      ComposeTrs({.rotation = turned, .scale = Vec3(2)});
  ExpectCenter(Render(), Vec3(0));
  scene_.objects[0].world_from_object = ComposeTrs({.scale = {-2, 2, 2}});
  ExpectCenter(Render(), Vec3(1));  // Mirrored, but still the front.
  scene_.objects[0] = {
      .mesh = quad_,
      .materials = {Add(both)},
      .world_from_object = ComposeTrs({.rotation = turned, .scale = Vec3(2)})};
  ExpectCenter(Render(), Vec3(1));

  // The back is lit like a front.
  scene_.objects[0].materials = {Add({.double_sided = true})};
  scene_.directional_lights = {
      {.direction = {0, 0, -1}, .illuminance = Vec3(1)}};
  ExpectCenter(Render(), Vec3((0.96f + 0.04f / 4) / kPi));
}

TEST_F(RendererTest, HidesWhatIsBehind) {
  AddObject(quad_, Add(Unlit({1, 0, 0})), {.position = {0, 0, 1}});
  AddObject(quad_, Add(Unlit({0, 1, 0})), {.scale = Vec3(2)});
  AddObject(quad_, Add(Unlit({0, 0, 1})),
            {.position = {0, 0, -1}, .scale = Vec3(2)});
  const Image image = Render();
  ExpectCenter(image, {1, 0, 0});
  ExpectColor(image, 0.1f, 0.5f, {0, 1, 0});
}

TEST_F(RendererTest, CutsOutAndBlends) {
  Material masked = Unlit({0, 1, 0});
  masked.alpha_mode = AlphaMode::kMask;
  masked.alpha_cutoff = 0.5f;
  masked.base_color_texture =
      AddTexture(2, {{255, 255, 255, 127}, {255, 255, 255, 129}});
  AddObject(quad_, Add(Unlit({1, 0, 0})),
            {.position = {0, 0, -1}, .scale = Vec3(2)});
  AddObject(quad_, Add(masked));
  const Image image = Render();
  ExpectColor(image, 0.25f, 0.5f, {1, 0, 0});
  ExpectColor(image, 0.75f, 0.5f, {0, 1, 0});

  // Listed from front to back, but drawn from back to front.
  scene_.objects.clear();
  Material glass = Unlit({0, 0, 1}, 0.5f);
  glass.alpha_mode = AlphaMode::kBlend;
  AddObject(quad_, Add(glass), {.position = {0, 0, 1}, .scale = Vec3(2)});
  glass.base_color = {.r = 0, .g = 1, .b = 0, .a = 0.25f};
  AddObject(quad_, Add(glass));
  AddObject(quad_, Add(Unlit({1, 0, 0})),
            {.position = {0, 0, -1}, .scale = Vec3(2)});
  ExpectCenter(Render(), {0.375f, 0.125f, 0.5f});

  // Opaque materials ignore alpha.
  scene_.objects.clear();
  AddObject(quad_, Add(Unlit({1, 1, 1}, 0.1f)));
  ExpectCenter(Render(), Vec3(1));
}

TEST_F(RendererTest, OverridesEqualAMaterialWithTheirValues) {
  scene_.environment.hdri.id = white_;
  scene_.environment.intensity = 0.4f;
  scene_.directional_lights = {{.direction = glm::normalize(Vec3(-1, -1, -2)),
                                .illuminance = Vec3(1),
                                .cast_shadows = false}};
  Material material{.base_color = {.r = 0.8f, .g = 0.4f, .b = 0.2f, .a = 0.9f},
                    .metallic = 0.2f,
                    .roughness = 0.6f,
                    .normal_strength = 0.5f,
                    .occlusion_strength = 0.3f,
                    .emissive = {0.1f, 0, 0.1f},
                    .emissive_strength = 0.5f,
                    .alpha_mode = AlphaMode::kMask,
                    .alpha_cutoff = 0.5f};
  material.base_color_texture =
      AddTexture(2, {{255, 255, 255, 255}, {255, 255, 255, 170}});
  material.normal_texture = AddTexture(1, {{190, 150, 230, 255}});
  material.occlusion_texture = AddTexture(1, {{60, 0, 0, 255}});
  const AssetId original = Add(material);

  struct Case {
    const char* name;
    MaterialOverride change;
    std::function<void(Material&)> apply;
  };
  const Color color{.r = 0.1f, .g = 0.9f, .b = 0.3f, .a = 0.6f};
  const std::vector<Case> cases = {
      {"base_color",
       {.base_color = color},
       [&](Material& m) { m.base_color = color; }},
      {"metallic", {.metallic = 0.9f}, [](Material& m) { m.metallic = 0.9f; }},
      {"roughness",
       {.roughness = 0.2f},
       [](Material& m) { m.roughness = 0.2f; }},
      {"normal_strength",
       {.normal_strength = 2.0f},
       [](Material& m) { m.normal_strength = 2; }},
      {"occlusion_strength",
       {.occlusion_strength = 1.0f},
       [](Material& m) { m.occlusion_strength = 1; }},
      {"emissive",
       {.emissive = Vec3(0, 1, 0)},
       [](Material& m) { m.emissive = {0, 1, 0}; }},
      {"emissive_strength",
       {.emissive_strength = 4.0f},
       [](Material& m) { m.emissive_strength = 4; }},
      {"alpha_cutoff", {.alpha_cutoff = 0.7f}, [](Material& m) {
         m.alpha_cutoff = 0.7f;
       }}};
  RenderObject& object = AddObject(sphere_, original);
  const Image unchanged = Render();
  object.overrides = {{}};
  EXPECT_EQ(Render().pixels, unchanged.pixels);
  for (const Case& c : cases) {
    SCOPED_TRACE(c.name);
    object.materials = {original};
    object.overrides = {c.change};
    const Image overridden = Render();
    EXPECT_NE(overridden.pixels, unchanged.pixels);
    Material changed = material;
    c.apply(changed);
    object.materials = {Add(changed)};
    object.overrides = {};
    EXPECT_EQ(Render().pixels, overridden.pixels);
  }
}

TEST_F(RendererTest, OverridesBelongToOneObjectAndSlot) {
  // The left half of the quad has slot 0, and the right half slot 1.
  Mesh mesh = Quad();
  const Mesh right = mesh;
  for (Vertex& vertex : mesh.vertices) {
    vertex.position.x = vertex.position.x / 2 - 0.25f;
  }
  for (Vertex vertex : right.vertices) {
    vertex.position.x = vertex.position.x / 2 + 0.25f;
    mesh.vertices.push_back(vertex);
  }
  for (const uint32_t index : right.indices) mesh.indices.push_back(index + 4);
  mesh.submeshes.push_back(mesh.submeshes[0]);
  mesh.submeshes[1].first_index = 6;
  mesh.submeshes[1].material_slot = 1;
  const AssetId halves = Add(EncodeMesh(mesh));
  const AssetId white = Add(Unlit(Vec3(1)));
  const MaterialOverride red{.base_color = Color{.r = 1, .g = 0, .b = 0}};
  const MaterialOverride blue{.base_color = Color{.r = 0, .g = 0, .b = 1}};
  // From top to bottom.
  const std::array<std::vector<MaterialOverride>, 4> overrides = {
      {{red, blue}, {}, {{}, red}, {blue}}};
  for (size_t i = 0; i < overrides.size(); ++i) {
    RenderObject& object =
        AddObject(halves, white,
                  {.position = {0, 0.75f - 0.5f * static_cast<float>(i), 0},
                   .scale = {2, 0.5f, 1}});
    object.materials = {white, white};
    object.overrides = overrides[i];
  }
  const Image image = Render();
  const std::array<std::pair<Vec3, Vec3>, 4> expected = {
      {{{1, 0, 0}, {0, 0, 1}},
       {Vec3(1), Vec3(1)},
       {Vec3(1), {1, 0, 0}},
       {{0, 0, 1}, Vec3(1)}}};
  for (size_t i = 0; i < expected.size(); ++i) {
    const float y = 0.125f + 0.25f * static_cast<float>(i);
    ExpectColor(image, 0.25f, y, expected[i].first);
    ExpectColor(image, 0.75f, y, expected[i].second);
  }
  EXPECT_EQ(loads_[white], 1);

  // Also without a material, and for slots that the mesh does not have.
  scene_.objects.resize(1);
  scene_.objects[0].world_from_object = ComposeTrs({.scale = Vec3(2)});
  scene_.objects[0].materials = {};
  scene_.objects[0].overrides = {
      {.base_color = Color{.r = 0, .g = 0, .b = 0}, .emissive = Vec3(0, 1, 0)},
      {},
      red};
  ExpectColor(Render(), 0.25f, 0.5f, {0, 1, 0});
}

TEST_F(RendererTest, BlendsLitSurfaces) {
  const Material glass{.base_color = {.r = 0, .g = 0, .b = 0, .a = 0.5f},
                       .emissive = Vec3(0.8f),
                       .alpha_mode = AlphaMode::kBlend};
  AddObject(quad_, Add(glass));
  ExpectCenter(Render(), Vec3(0.4f));

  // Parts of one mesh are not sorted. The one in front, which comes first, must
  // not hide the other.
  Mesh mesh = Quad();
  const Mesh behind = mesh;
  for (Vertex vertex : behind.vertices) {
    vertex.position.z = -0.5f;
    mesh.vertices.push_back(vertex);
  }
  for (const uint32_t index : behind.indices) mesh.indices.push_back(index + 4);
  mesh.submeshes[0].index_count = 12;
  scene_.objects[0].mesh = Add(EncodeMesh(mesh));
  ExpectCenter(Render(), Vec3(0.6f));
}

TEST_F(RendererTest, DrawsManyInstances) {
  const std::array materials = {Add(Unlit({1, 0, 0})), Add(Unlit({0, 1, 0}))};
  constexpr int kPerSide = 20;  // More than fit at first.
  for (int i = 0; i < kPerSide * kPerSide; ++i) {
    const int x = i % kPerSide;
    const int y = i / kPerSide;
    const auto place = [](int cell) {
      return (static_cast<float>(cell) + 0.5f) * 2 / kPerSide - 1;
    };
    AddObject(
        quad_, materials[static_cast<size_t>((x + y) % 2)],
        {.position = {place(x), place(y), 0}, .scale = Vec3(2.0f / kPerSide)});
  }
  const Image image = Render(200);
  for (int y = 0; y < kPerSide; ++y) {
    for (int x = 0; x < kPerSide; ++x) {
      const auto pixel = image.at(x * 10 + 5, 199 - (y * 10 + 5));
      ASSERT_GE(pixel[(x + y) % 2 == 0 ? 0 : 1], 254) << x << ", " << y;
      ASSERT_LE(pixel[(x + y) % 2 == 0 ? 1 : 0], 1) << x << ", " << y;
    }
  }
}

TEST_F(RendererTest, SkyIsAroundTheCamera) {
  // Each side has its own color.
  const auto color = [](const Vec3& d) {
    const Vec3 a = glm::abs(d);
    if (a.x > a.y && a.x > a.z) return d.x > 0 ? Vec3(1, 0, 0) : Vec3(0, 1, 1);
    if (a.y > a.z) return d.y > 0 ? Vec3(0, 1, 0) : Vec3(1, 0, 1);
    return d.z > 0 ? Vec3(0, 0, 1) : Vec3(1, 1, 0);
  };
  scene_.environment = {
      .hdri = {.id = Add(EncodeEnvironmentMap(MakeEnvironment(color))),
               .path = ""}};
  scene_.camera->settings.projection = Projection::kPerspective;
  const auto look = [&](const Vec3& euler) {
    scene_.camera->view_from_world = glm::inverse(ComposeTrs(
        {.position = {3, 4, 5}, .rotation = QuatFromEulerDegrees(euler)}));
    return Render();
  };
  ExpectCenter(look({0, 0, 0}), color({0, 0, -1}));
  ExpectCenter(look({0, -90, 0}), color({1, 0, 0}));
  ExpectCenter(look({0, 90, 0}), color({-1, 0, 0}));
  ExpectCenter(look({0, 180, 0}), color({0, 0, 1}));
  ExpectCenter(look({90, 0, 0}), color({0, 1, 0}));
  ExpectCenter(look({-90, 0, 0}), color({0, -1, 0}));
  // Looking at an edge between two sides.
  const Image edge = look({0, -45, 0});
  ExpectColor(edge, 0.4f, 0.5f, color({0, 0, -1}));
  ExpectColor(edge, 0.6f, 0.5f, color({1, 0, 0}));

  // Turning it to the left moves what was on the right (+X) ahead (-Z).
  scene_.environment.rotation = kPi / 2;
  ExpectCenter(look({0, 0, 0}), color({1, 0, 0}));
  // A mirror shows what is behind the camera, which is now -X.
  AddObject(quad_, Add({.metallic = 1, .roughness = 0}),
            {.position = {3, 4, 3}, .scale = Vec3(9)});
  const auto mirrored = look({0, 0, 0}).at(32, 32);
  EXPECT_LT(mirrored[0], 40);
  EXPECT_GT(mirrored[1], 220);
  EXPECT_GT(mirrored[2], 220);
}

TEST_F(RendererTest, NeutralEnvironmentIsBrighterAbove) {
  scene_.environment = {};
  AddObject(sphere_, Add(Material{}));
  const Image image = Render();
  const auto top = image.at(32, 6);
  const auto bottom = image.at(32, 58);
  EXPECT_GT(top[0], bottom[0] + 30);
  EXPECT_NEAR(top[0], top[2], 1);  // Gray.
  EXPECT_GT(bottom[0], 60);
}

TEST_F(RendererTest, Tonemaps) {
  AddObject(quad_, Add(Material{.base_color = {.r = 0, .g = 0, .b = 0},
                                .emissive = {1, 0.5f, 0.1f},
                                .emissive_strength = 4}));
  scene_.camera->settings.tonemapper = Tonemapper::kNone;
  ExpectCenter(Render(), {1, 1, 0.4f});
  // Calculated from the published formulas with a separate script.
  scene_.camera->settings.tonemapper = Tonemapper::kNeutral;
  ExpectCenter(Render(), {0.9833f, 0.6400f, 0.3653f});
  scene_.camera->settings.tonemapper = Tonemapper::kAces;
  ExpectCenter(Render(), {0.9396f, 0.8113f, 0.4800f});
}

TEST_F(RendererTest, SurvivesExtremeLight) {
  AddObject(sphere_, Add({.metallic = 1, .roughness = 0}));
  scene_.directional_lights = {
      {.direction = {0, 0, -1}, .illuminance = Vec3(kMaxLightIntensity)}};
  scene_.local_lights = {{.position = {0, 0, 0.5f},  // On the surface.
                          .intensity = Vec3(kMaxLightIntensity),
                          .range = kMaxLightRange}};
  for (const Tonemapper tonemapper :
       {Tonemapper::kNeutral, Tonemapper::kAces, Tonemapper::kNone}) {
    scene_.camera->settings.tonemapper = tonemapper;
    scene_.camera->settings.exposure = 32;
    // Not black, which is how a number that is not finite looks.
    ExpectCenter(Render(), Vec3(1));
  }
}

TEST_F(RendererTest, LightCannotBecomeInfinite) {
  // Infinity times the 0 of an opaque pane would not be a number.
  AddObject(quad_, Add({.emissive = Vec3(1), .emissive_strength = 1e9f}));
  Material pane = Unlit(Vec3(0.5f));
  pane.alpha_mode = AlphaMode::kBlend;
  AddObject(quad_, Add(pane), {.position = {0, 0, 1}, .scale = Vec3(2)});
  ExpectCenter(Render(), Vec3(0.5f));

  // A light exactly at the center of a pixel, on the surface.
  scene_.objects.clear();
  AddObject(quad_, Add(Material{.emissive = Vec3(0.5f)}));
  scene_.local_lights = {{.position = {1.0f / kSize, -1.0f / kSize, 0},
                          .intensity = Vec3(1),
                          .range = 10}};
  ExpectCenter(Render(), Vec3(0.5f));
}

TEST_F(RendererTest, ReplacesWhatIsMissing) {
  const AssetId missing_mesh = AssetId::Random();
  const AssetId missing_material = AssetId::Random();
  Material material{.unlit = true};
  material.base_color_texture.texture.id = AssetId::Random();
  AddObject(missing_mesh, missing_material, {.position = {-0.5f, 0, 0}});
  AddObject(quad_, Add(material), {.position = {0.5f, 0, 0}});
  scene_.environment = {.hdri = {.id = AssetId::Random(), .path = ""}};
  for (int i = 0; i < 2; ++i) {
    const Image image = Render();
    ExpectColor(image, 0.25f, 0.5f, {1, 0, 1});
    ExpectColor(image, 0.75f, 0.5f, {1, 0, 1});
  }
  // Each is reported once.
  const std::vector<LogEntry> entries = log_->Entries();
  EXPECT_EQ(std::ranges::count(entries, LogLevel::kError, &LogEntry::level), 4);

  // Once it exists, it is used.
  files_[missing_material] = *EncodeMaterial(types_, Unlit({0, 1, 0}));
  renderer_->ReloadAssets({{missing_material}});
  ExpectColor(Render(), 0.25f, 0.5f, {0, 1, 0});
}

TEST_F(RendererTest, LoadsAssetsOnceUntilTheyChange) {
  Material material{.unlit = true};
  material.base_color_texture = AddTexture(1, {{255, 0, 0, 255}});
  const AssetId texture = material.base_color_texture.texture.id;
  const AssetId id = Add(material);
  AddObject(quad_, id);
  Render();
  ExpectCenter(Render(), {1, 0, 0});
  EXPECT_EQ(loads_[quad_], 1);
  EXPECT_EQ(loads_[id], 1);
  EXPECT_EQ(loads_[texture], 1);

  files_[texture] = files_[AddTexture(1, {{0, 0, 255, 255}}).texture.id];
  ExpectCenter(Render(), {1, 0, 0});
  renderer_->ReloadAssets({{texture}});
  ExpectCenter(Render(), {0, 0, 1});
  files_[quad_] = files_[sphere_];
  renderer_->ReloadAssets({{quad_}});
  const Image image = Render();
  ExpectCenter(image, {0, 0, 1});
  ExpectColor(image, 0.03f, 0.03f, Vec3(0));  // Round now.
  EXPECT_EQ(loads_[quad_], 2);
}

TEST_F(RendererTest, ImagesWaitForAssetsThatJobsLoad) {
  scene_.environment.hdri.id = white_;
  scene_.environment.intensity = 0.5f;
  Material material;
  material.base_color_texture = AddTexture(1, {{255, 128, 0, 255}});
  AddObject(sphere_, Add(material));
  AddObject(box_, AssetId::Random());
  const Image expected = Render();
  JobSystem jobs(4);
  StatusOr<std::unique_ptr<Renderer>> renderer = CreateTestRenderer(
      {.logger = &logger_,
       .load_asset = [this](const AssetId& id) -> StatusOr<std::string> {
         const auto it = files_.find(id);
         if (it != files_.end()) return it->second;
         return Status(StatusCode::kNotFound, "no such asset");
       },
       .jobs = &jobs,
       .enable_validation = true});
  ASSERT_EQ(renderer.status(), OkStatus());
  renderer_ = *std::move(renderer);
  EXPECT_EQ(Render().pixels, expected.pixels);
  EXPECT_FALSE(renderer_->IsLoading());
  AddObject(quad_, Add(Unlit({0, 1, 0})), {.position = {0, 0, 2}});
  EXPECT_EQ(renderer_->Preload(scene_), OkStatus());
  EXPECT_FALSE(renderer_->IsLoading());
  ExpectCenter(Render(), {0, 1, 0});
  renderer_ = nullptr;  // Before the jobs.
}

TEST_F(RendererTest, UsesAsManyLightsAsItCan) {
  AddObject(quad_, Add(Material{}));
  for (int i = 0; i < 6; ++i) {
    scene_.directional_lights.push_back(
        {.direction = {0, 0, -1}, .illuminance = Vec3(0.25f)});
  }
  for (int i = 0; i < 300; ++i) {
    scene_.local_lights.push_back(
        {.position = {0, 0, 1}, .intensity = Vec3(1.0f / 256), .range = 1000});
  }
  Render();
  // Four and 256 of them.
  ExpectCenter(Render(), Vec3((0.96f + 0.04f / 4) / kPi * 2));
  // Looking for an object does not make the warning come back.
  EXPECT_EQ(renderer_->FindObject(scene_, 9, 9, 4, 4).status(), OkStatus());
  Render();
  const std::vector<LogEntry> entries = log_->Entries();
  ASSERT_EQ(std::ranges::count(entries, LogLevel::kWarning, &LogEntry::level),
            1);
  EXPECT_THAT(entries.back().message, HasSubstr("Too many lights"));
}

TEST_F(RendererTest, SmoothsEdges) {
  AddObject(quad_, Add(Unlit(Vec3(1))),
            {.rotation = QuatFromEulerDegrees({0, 0, 20})});
  const auto count_gray = [](const Image& image) {
    return std::ranges::count_if(image.pixels, [](const auto& pixel) {
      return pixel[0] > 1 && pixel[0] < 254;  // Noise is added to all.
    });
  };
  EXPECT_GT(count_gray(Render()), 50);
  StatusOr<std::unique_ptr<Renderer>> renderer = Create(false);
  ASSERT_EQ(renderer.status(), OkStatus());
  renderer_ = *std::move(renderer);
  const Image image = Render();
  EXPECT_EQ(count_gray(image), 0);
  ExpectCenter(image, Vec3(1));
}

TEST_F(RendererTest, RefusesWhatItCannotDraw) {
  EXPECT_EQ(renderer_->RenderImage(scene_, 0, 10).status().code(),
            StatusCode::kInvalidArgument);
  EXPECT_EQ(
      renderer_->RenderImage(scene_, 10, kMaxRenderSize + 1).status().code(),
      StatusCode::kInvalidArgument);
  scene_.camera.reset();
  EXPECT_EQ(renderer_->RenderImage(scene_, 10, 10).status().code(),
            StatusCode::kFailedPrecondition);
}

// The camera looks at a white wall at z = 0, two units wide and high.
class ShadowTest : public RendererTest {
 protected:
  void SetUp() override {
    RendererTest::SetUp();
    if (!renderer_) return;
    material_ = Add(Material{});
    AddObject(quad_, material_);
    // With this much light, the wall is white where nothing hides the light.
    scene_.directional_lights = {
        {.direction = {0, 0, -1}, .illuminance = Vec3(kPi), .angular_size = 0}};
  }

  static int Brightness(const Image& image, int x, int y) {
    return image.at(x, y)[0];
  }
  // In the middle row, how many units of the wall are hidden, counting partly
  // hidden places in proportion.
  static float HiddenWidth(const Image& image) {
    const float lit = Light(image, image.width - 1);
    float hidden = 0;
    for (int x = 0; x < image.width; ++x) hidden += 1 - Light(image, x) / lit;
    return hidden * 2 / static_cast<float>(image.width);
  }
  static float Light(const Image& image, int x) {
    const auto pixel = image.at(x, image.height / 2);
    return LinearFromSrgb(Vec3(static_cast<float>(pixel[0]) / 255)).x;
  }

  // How many pixels differ by more than `tolerance` when `light` casts shadows.
  template <typename Light>
  int CountDifferences(Light& light, int tolerance = 1) {
    light.cast_shadows = false;
    const Image without = Render(128);
    light.cast_shadows = true;
    const Image with = Render(128);
    int differences = 0;
    int lit = 0;
    for (size_t i = 0; i < with.pixels.size(); ++i) {
      const int difference = with.pixels[i][0] - without.pixels[i][0];
      differences += std::abs(difference) > tolerance ? 1 : 0;
      lit += without.pixels[i][0] > 20 ? 1 : 0;
    }
    EXPECT_GT(lit, 500);  // Otherwise the result means nothing.
    return differences;
  }
  void LookFrom(const Vec3& position, const Vec3& euler) {
    scene_.camera = RenderCamera{
        .view_from_world = glm::inverse(ComposeTrs(
            {.position = position, .rotation = QuatFromEulerDegrees(euler)})),
        .settings = {.fov = 1.5f, .tonemapper = Tonemapper::kNone}};
  }

  AssetId material_;
};

TEST_F(ShadowTest, FallWhereTheyShould) {
  // Comes from the upper right, at 45 degrees. The box is beside the view, one
  // unit in front of the wall, so its shadow is one unit to the left and down.
  scene_.directional_lights[0].direction = glm::normalize(Vec3(-1, -1, -1));
  AddObject(box_, material_,
            {.position = {1.5f, 1.25f, 1}, .scale = {0.5f, 0.5f, 0.001f}});
  const Image image = Render(200);
  // From 0.25 to 0.75, and from 0 to 0.5 units, with a small gap for the bias.
  for (const auto& [x, y, hidden] :
       {std::tuple(0.3f, 0.05f, true), std::tuple(0.7f, 0.05f, true),
        std::tuple(0.3f, 0.45f, true), std::tuple(0.7f, 0.45f, true),
        std::tuple(0.5f, 0.25f, true), std::tuple(0.2f, 0.25f, false),
        std::tuple(0.8f, 0.25f, false), std::tuple(0.5f, -0.05f, false),
        std::tuple(0.5f, 0.55f, false), std::tuple(-0.5f, -0.5f, false)}) {
    const int value = Brightness(image, static_cast<int>((x + 1) * 100),
                                 static_cast<int>((1 - y) * 100));
    if (hidden) {
      EXPECT_EQ(value, 0) << x << ", " << y;
    } else {
      EXPECT_GT(value, 150) << x << ", " << y;
    }
  }
}

TEST_F(ShadowTest, SurfacesDoNotShadowThemselves) {
  // A large floor and round objects, near and far, must look the same with and
  // without shadows wherever nothing is in the way.
  scene_.objects.clear();
  AddObject(quad_, material_).world_from_object = ComposeTrs(
      {.rotation = QuatFromEulerDegrees({-90, 0, 0}), .scale = Vec3(1'000)});
  scene_.camera = RenderCamera{
      .view_from_world = glm::inverse(
          ComposeTrs({.position = {30, 1.5f, -20},
                      .rotation = QuatFromEulerDegrees({-20, 30, 0})})),
      .settings = {.fov = 1.2f, .tonemapper = Tonemapper::kNone}};
  for (const float angular_size : {0.0f, 0.0093f, 0.2f}) {
    // From straight above to 3 degrees above the horizon.
    for (const float height : {90.0f, 60.0f, 30.0f, 10.0f, 3.0f}) {
      RenderDirectionalLight& light = scene_.directional_lights[0];
      light.angular_size = angular_size;
      light.direction = QuatFromEulerDegrees({-height, 70, 0}) * kWorldForward;
      light.illuminance = Vec3(kPi / std::sin(glm::radians(height)) / 2);
      light.cast_shadows = false;
      const Image without = Render(128);
      light.cast_shadows = true;
      const Image with = Render(128);
      int differences = 0;
      for (size_t i = 0; i < with.pixels.size(); ++i) {
        differences +=
            std::abs(with.pixels[i][0] - without.pixels[i][0]) > 1 ? 1 : 0;
      }
      EXPECT_EQ(differences, 0) << height << " degrees, size " << angular_size;
      EXPECT_GT(without.at(64, 100)[0], 100);
    }
  }
}

TEST_F(ShadowTest, CornersStayBright) {
  // A floor and a wall, near and far, with light on both.
  scene_.objects.clear();
  AddObject(quad_, material_,
            {.position = {0, 0, 35},
             .rotation = QuatFromEulerDegrees({-90, 0, 0}),
             .scale = Vec3(80)});
  AddObject(quad_, material_, {.position = {0, 40, -5}, .scale = Vec3(80)});
  for (const float distance : {3.0f, 20.0f, 35.0f}) {
    for (const float height : {20.0f, 45.0f, 70.0f}) {
      LookFrom({1, distance / 2, distance - 5}, {-26, 0, 0});
      RenderDirectionalLight& light = scene_.directional_lights[0];
      light.angular_size = 0.0093f;
      light.direction = QuatFromEulerDegrees({-height, 20, 0}) * kWorldForward;
      light.illuminance = Vec3(2);
      EXPECT_EQ(CountDifferences(light, 3), 0) << distance << ", " << height;
    }
  }
}

TEST_F(ShadowTest, GetSofterWithDistance) {
  // Hides the left half of the wall. The light is 0.1 units wide at a distance
  // of 1, so the edge of the shadow is as wide as a tenth of the distance.
  constexpr float kAngle = 0.1f;
  // Between the wall and what hides it from the light.
  scene_.camera->view_from_world = ComposeTrs({.position = {0, 0, -0.3f}});
  scene_.directional_lights[0].angular_size = kAngle;
  RenderObject& blocker = AddObject(box_, material_);
  for (const float distance : {0.5f, 2.0f, 4.0f}) {
    blocker.world_from_object =
        ComposeTrs({.position = {-5, 0, distance}, .scale = {10, 10, 0.001f}});
    const Image image = Render(1024);
    const float lit = Light(image, 1023);
    int partly = 0;
    for (int x = 0; x < image.width; ++x) {
      const float light = Light(image, x) / lit;
      partly += light > 0.02f && light < 0.98f ? 1 : 0;
    }
    const float width = static_cast<float>(partly) * 2 / 1024;
    // Where little is hidden, few samples notice it, so the outermost part of
    // the edge is lost.
    EXPECT_GT(width, 0.6f * kAngle * distance) << distance;
    EXPECT_LT(width, 1.2f * kAngle * distance + 0.03f) << distance;
    // The middle of the edge stays where it is.
    EXPECT_NEAR(HiddenWidth(image), 1, 0.02f + 0.02f * distance) << distance;
  }
}

TEST_F(ShadowTest, StaySharpBesideFartherThings) {
  // Hides the left half from close by, so that the edge is thin.
  scene_.directional_lights[0].angular_size = 0.1f;
  scene_.camera->view_from_world = ComposeTrs({.position = {0, 0, -0.15f}});
  AddObject(box_, material_,
            {.position = {-5, 0, 0.2f}, .scale = {10, 10, 0.001f}});
  const Image alone = Render(512);
  // Far away, and hides nothing at the edge, only what is farther right.
  AddObject(box_, material_,
            {.position = {5.22f, 0, 4}, .scale = {10, 10, 0.001f}});
  const Image both = Render(512);
  EXPECT_LT(Brightness(both, 500, 256), 10);
  for (int x = 200; x < 258; ++x) {
    EXPECT_NEAR(Light(both, x), Light(alone, x), 0.02f) << x;
  }
}

TEST_F(ShadowTest, FadeOutAtTheirLastDistance) {
  AddObject(box_, material_, {.position = {3, 0, 3}});
  scene_.directional_lights[0].direction = glm::normalize(Vec3(-1, 0, -1));
  // The wall is 5 meters away.
  int previous = 255;
  int between = 0;
  for (int i = 0; i < 25; ++i) {
    scene_.directional_lights[0].shadow_distance =
        4.9f + 0.02f * static_cast<float>(i);
    const int brightness = Brightness(Render(), 32, 32);
    EXPECT_LE(brightness, previous);
    between += brightness > 30 && brightness < 180 ? 1 : 0;
    previous = brightness;
  }
  EXPECT_EQ(previous, 0);
  EXPECT_GE(between, 3);
}

TEST_F(ShadowTest, FollowTheSettings) {
  // Between the light and the wall, but not between the camera and the wall:
  // the light comes from the right.
  scene_.directional_lights[0].direction = glm::normalize(Vec3(-1, 0, -1));
  const RenderObject blocker{.mesh = box_,
                             .materials = {material_},
                             .world_from_object = ComposeTrs(
                                 {.position = {3, 0, 3}, .scale = Vec3(1)})};
  const auto is_hidden = [&] { return Brightness(Render(), 32, 32) < 100; };
  EXPECT_FALSE(is_hidden());
  scene_.objects.push_back(blocker);
  EXPECT_TRUE(is_hidden());

  scene_.objects[1].cast_shadows = false;
  EXPECT_FALSE(is_hidden());
  scene_.objects[1].cast_shadows = true;
  scene_.objects[0].receive_shadows = false;
  EXPECT_FALSE(is_hidden());
  scene_.objects[0].receive_shadows = true;
  RenderDirectionalLight& light = scene_.directional_lights[0];
  light.cast_shadows = false;
  EXPECT_FALSE(is_hidden());
  light.cast_shadows = true;
  light.shadow_distance = 4;  // The wall is 5 meters away.
  EXPECT_FALSE(is_hidden());
  light.shadow_distance = 100;
  EXPECT_TRUE(is_hidden());

  // The first light that casts shadows has them, the others shine through.
  const RenderDirectionalLight shadowed = light;
  scene_.directional_lights = {shadowed, shadowed};
  scene_.directional_lights[0].cast_shadows = false;
  scene_.directional_lights[0].illuminance = {kPi, 0, 0};
  scene_.directional_lights[1].illuminance = {0, kPi, 0};
  const Image image = Render();
  EXPECT_GT(image.at(32, 32)[0], 100);
  EXPECT_EQ(image.at(32, 32)[1], 0);
}

TEST_F(ShadowTest, DependOnTheMaterial) {
  scene_.directional_lights[0].direction = glm::normalize(Vec3(-1, 0, -1));
  AddObject(quad_, material_, {.position = {3, 0, 3}, .scale = Vec3(2)});
  const auto hidden_by = [&](const Material& material) {
    scene_.objects[1].materials = {Add(material)};
    const Image image = Render();
    // The left and the right half.
    return std::pair(Brightness(image, 20, 32) < 100,
                     Brightness(image, 44, 32) < 100);
  };
  EXPECT_EQ(hidden_by({}), std::pair(true, true));
  // Glass lets light through.
  EXPECT_EQ(hidden_by({.alpha_mode = AlphaMode::kBlend}),
            std::pair(false, false));
  // Holes in a texture are holes in the shadow.
  Material fence{.alpha_mode = AlphaMode::kMask};
  fence.base_color_texture =
      AddTexture(2, {{255, 255, 255, 255}, {255, 255, 255, 0}});
  EXPECT_EQ(hidden_by(fence), std::pair(true, false));
  fence.base_color.a = 0.4f;
  EXPECT_EQ(hidden_by(fence), std::pair(false, false));
  // The same with what the object overrides.
  scene_.objects[1].overrides = {{.alpha_cutoff = 0.3f}};
  EXPECT_EQ(hidden_by(fence), std::pair(true, false));
  scene_.objects[1].overrides = {{.base_color = Color{}}};
  EXPECT_EQ(hidden_by(fence), std::pair(true, false));
  scene_.objects[1].overrides = {};

  // Also if the light sees the back of a surface that has only a front.
  scene_.objects[1].world_from_object =
      ComposeTrs({.position = {3, 0, 3},
                  .rotation = QuatFromEulerDegrees({0, 180, 0}),
                  .scale = Vec3(2)});
  EXPECT_EQ(hidden_by({}), std::pair(true, true));
}

TEST_F(ShadowTest, ContinueAcrossCascades) {
  // A long wall beside a floor. Its shadow is equally wide everywhere, near and
  // far, although several cascades show it.
  scene_.objects.clear();
  AddObject(quad_, material_).world_from_object = ComposeTrs(
      {.rotation = QuatFromEulerDegrees({-90, 0, 0}), .scale = Vec3(400)});
  AddObject(box_, material_, {.position = {1, 0, -50}, .scale = {0.2f, 2, 90}});
  scene_.directional_lights[0].direction = glm::normalize(Vec3(-1, -1, 0));
  scene_.camera = RenderCamera{
      .view_from_world = glm::inverse(ComposeTrs({.position = {0, 3, 0}})),
      .settings = {.tonemapper = Tonemapper::kNone}};
  constexpr uint32_t kLarge = 1024;
  const Image image = Render(kLarge);
  const Mat4 clip_from_world =
      scene_.camera->ClipFromView(1) * scene_.camera->view_from_world;
  const auto brightness_at = [&](const Vec3& point) {
    const Vec4 clip = clip_from_world * Vec4(point, 1);
    return Brightness(image,
                      static_cast<int>((clip.x / clip.w + 1) / 2 * kLarge),
                      static_cast<int>((1 - clip.y / clip.w) / 2 * kLarge));
  };
  // The upper left edge of the wall is at x = 0.9 and y = 1, so its shadow is
  // at x = -0.1.
  for (int i = 0; i < 292; ++i) {
    const float z = -7 - 0.25f * static_cast<float>(i);
    // The bias and the blur take a few texels, which are larger far away.
    const float tolerance = 0.05f - z * 0.01f;
    ASSERT_LT(brightness_at({std::min(-0.1f + tolerance, 0.4f), 0, z}), 80)
        << z;
    ASSERT_GT(brightness_at({-0.1f - tolerance, 0, z}), 150) << z;
  }
}

TEST_F(RendererTest, ManySmallLightsShineWhereTheyAre) {
  // Each lights only its own spot on a wall, in its own color.
  constexpr int kSide = 10;
  AddObject(quad_, Add(Material{}), {.scale = Vec3(4)});
  const auto place = [](int i) {
    return (static_cast<float>(i) + 0.5f) / kSide * 2 - 1;
  };
  const auto color = [](int i) {
    return Vec3(i % 2, i / 2 % 2, i / 4 % 2) * 0.6f + 0.2f;
  };
  for (int i = 0; i < kSide * kSide; ++i) {
    scene_.local_lights.push_back(
        {.position = {place(i % kSide), place(i / kSide), 0.06f},
         .intensity = color(i) * 0.006f,
         .range = 0.09f});
  }
  for (const Projection projection :
       {Projection::kOrthographic, Projection::kPerspective}) {
    scene_.camera->settings.projection = projection;
    scene_.camera->settings.fov = 2 * std::atan(1 / 5.0f);  // As large.
    const Image image = Render(200);
    for (int i = 0; i < kSide * kSide; ++i) {
      const auto pixel =
          image.at(static_cast<int>((place(i % kSide) + 1) * 100),
                   static_cast<int>((1 - place(i / kSide)) * 100));
      // Compared with each other, since brightness is not the point here.
      const auto linear = [&](size_t channel) {
        return LinearFromSrgb(Vec3(static_cast<float>(pixel[channel]) / 255)).x;
      };
      const float sum = linear(0) + linear(1) + linear(2);
      ASSERT_GT(sum, 0.1f) << i;
      const Vec3 expected = color(i) / (color(i).x + color(i).y + color(i).z);
      EXPECT_NEAR(linear(0) / sum, expected.x, 0.03f) << i;
      EXPECT_NEAR(linear(1) / sum, expected.y, 0.03f) << i;
      EXPECT_NEAR(linear(2) / sum, expected.z, 0.03f) << i;
    }
  }
}

// Without the sun. Light comes from `scene_.local_lights`.
class LocalShadowTest : public ShadowTest {
 protected:
  void SetUp() override {
    ShadowTest::SetUp();
    scene_.directional_lights.clear();
  }
};

TEST_F(LocalShadowTest, FallWhereTheyShould) {
  // Beside the view, 2 units in front of the wall. The box is halfway, so its
  // shadow on the wall is twice as large, and twice as far from the light.
  RenderLocalLight light{.position = {1.5f, 0, 2},
                         .intensity = Vec3(20),
                         .range = 100,
                         .cast_shadows = true};
  AddObject(box_, material_,
            {.position = {1.1f, 0.2f, 1}, .scale = {0.1f, 0.1f, 0.001f}});
  // From 0.6 to 0.8 and from 0.3 to 0.5 units, with soft edges.
  for (const bool is_spot : {false, true}) {
    light.is_spot = is_spot;
    light.direction = glm::normalize(Vec3(-1, 0, -1));
    light.inner_angle = 1;
    light.outer_angle = 1;
    scene_.local_lights = {light};
    const Image image = Render(200);
    for (const auto& [x, y, hidden] :
         {std::tuple(0.65f, 0.35f, true), std::tuple(0.75f, 0.35f, true),
          std::tuple(0.65f, 0.45f, true), std::tuple(0.75f, 0.45f, true),
          std::tuple(0.7f, 0.4f, true), std::tuple(0.53f, 0.4f, false),
          std::tuple(0.87f, 0.4f, false), std::tuple(0.7f, 0.23f, false),
          std::tuple(0.7f, 0.57f, false), std::tuple(-0.5f, -0.5f, false)}) {
      const int value = Brightness(image, static_cast<int>((x + 1) * 100),
                                   static_cast<int>((1 - y) * 100));
      if (hidden) {
        EXPECT_LT(value, 5) << x << ", " << y << ", " << is_spot;
      } else {
        EXPECT_GT(value, 60) << x << ", " << y << ", " << is_spot;
      }
    }
  }
}

TEST_F(LocalShadowTest, SurfacesDoNotShadowThemselves) {
  // Inside a room, seen from the middle in all directions. The light is off
  // center, but meets both walls of each corner at 15 degrees or more.
  scene_.objects.clear();
  Material inside;
  inside.double_sided = true;
  AddObject(box_, Add(inside), {.scale = {8, 6, 10}});
  scene_.local_lights = {{.position = {1, 0.5f, -1},
                          .intensity = Vec3(30),
                          .range = 30,
                          .cast_shadows = true}};
  for (const Vec3 euler : {Vec3(0, 0, 0), Vec3(0, 90, 0), Vec3(0, 180, 0),
                           Vec3(0, 270, 0), Vec3(90, 0, 0), Vec3(-90, 0, 0)}) {
    LookFrom({}, euler);
    EXPECT_EQ(CountDifferences(scene_.local_lights[0]), 0)
        << euler.x << ", " << euler.y;
  }

  // With so many other lights that each view gets few texels.
  const RenderLocalLight alone = scene_.local_lights[0];
  scene_.local_lights.assign(42, alone);
  for (RenderLocalLight& other : scene_.local_lights) {
    other.position = {-2, -1, 2};
    other.intensity = Vec3(1e-6f);
  }
  scene_.local_lights[0].intensity = alone.intensity;
  for (int turn = 0; turn < 360; turn += 30) {
    LookFrom({}, {10, static_cast<float>(turn), 0});
    EXPECT_EQ(CountDifferences(scene_.local_lights[0]), 0) << turn;
  }
  scene_.local_lights = {alone};
  RenderLocalLight& light = scene_.local_lights[0];

  // As a spot light, narrow and so wide that it needs six views.
  light.is_spot = true;
  light.direction = glm::normalize(Vec3(-1, -1, 0.5f));
  for (const float angle : {0.4f, 1.0f, 1.5f}) {
    light.outer_angle = angle;
    light.inner_angle = angle;
    LookFrom({3, 2, -4}, {-30, 150, 0});
    EXPECT_EQ(CountDifferences(light), 0) << angle;
  }

  // Far away, where it has few texels.
  light.is_spot = false;
  scene_.objects.clear();
  AddObject(quad_, material_, {.position = {0, 0, -5}, .scale = Vec3(16)});
  LookFrom({0, 0, 400}, {0, 0, 0});
  scene_.camera->settings.fov = 0.02f;
  EXPECT_EQ(CountDifferences(light), 0);
}

TEST_F(LocalShadowTest, SkimmingLightLeavesNoSpeckles) {
  // Low above a floor, which the light meets at down to 2 degrees.
  scene_.objects.clear();
  AddObject(quad_, material_,
            {.rotation = QuatFromEulerDegrees({-90, 0, 0}), .scale = Vec3(60)});
  for (const float height : {1.0f, 0.5f}) {
    scene_.local_lights = {{.position = {1, height, -3},
                            .intensity = Vec3(300),
                            .range = 60,
                            .cast_shadows = true}};
    for (const float turn : {0.0f, 45.0f, 160.0f}) {
      LookFrom({0, 4, 0}, {-35, turn, 0});
      EXPECT_EQ(CountDifferences(scene_.local_lights[0]), 0)
          << height << ", " << turn;
    }
    // The same for a spot light in a view that is not along an axis.
    RenderLocalLight& light = scene_.local_lights[0];
    light.is_spot = true;
    light.direction = glm::normalize(Vec3(-1, -0.4f, -0.7f));
    light.inner_angle = 0.9f;
    light.outer_angle = 0.9f;
    LookFrom({-3, 6, 2}, {-50, 20, 0});
    EXPECT_EQ(CountDifferences(light), 0) << height;
    // Narrow, so that the view covers little and depth changes slowly in it.
    light.direction = glm::normalize(Vec3(0, -height, -12));
    light.inner_angle = 0.2f;
    light.outer_angle = 0.2f;
    LookFrom({1, 5, -8}, {-35, 0, 0});
    EXPECT_EQ(CountDifferences(light), 0) << height;
  }
}

TEST_F(LocalShadowTest, FallInEveryDirection) {
  // A small box between the light and each wall. The camera sees the wall from
  // between them.
  scene_.objects.clear();
  Material inside;
  inside.double_sided = true;
  AddObject(box_, Add(inside), {.scale = Vec3(8)});
  scene_.local_lights = {
      {.intensity = Vec3(30), .range = 30, .cast_shadows = true}};
  AddObject(box_, material_);
  for (const Vec3 euler : {Vec3(0, 0, 0), Vec3(0, 90, 0), Vec3(0, 180, 0),
                           Vec3(0, 270, 0), Vec3(90, 0, 0), Vec3(-90, 0, 0),
                           // Towards an edge and a corner of the room.
                           Vec3(0, 45, 0), Vec3(35.3f, 45, 0)}) {
    const Quat turn = QuatFromEulerDegrees(euler);
    scene_.objects[1].world_from_object =
        ComposeTrs({.position = turn * Vec3(0, 0, -1),
                    .rotation = turn,
                    .scale = Vec3(0.2f)});
    LookFrom(turn * Vec3(0, 0, -1.5f), euler);
    const Image image = Render(128);
    EXPECT_EQ(Brightness(image, 64, 64), 0) << euler.x << ", " << euler.y;
    // The shadow is a tenth of the distance to each side.
    EXPECT_GT(Brightness(image, 100, 64), 60) << euler.x << ", " << euler.y;
    EXPECT_GT(Brightness(image, 64, 28), 60) << euler.x << ", " << euler.y;
  }
}

TEST_F(LocalShadowTest, EachLightHasItsOwn) {
  // A pole between the wall and lights to its left, right and front.
  scene_.camera->view_from_world = ComposeTrs({.position = {0, 0, -0.3f}});
  AddObject(box_, material_,
            {.position = {0, 0, 1}, .scale = {0.2f, 9, 0.01f}});
  const auto light = [](float x, const Vec3& color) {
    return RenderLocalLight{.position = {x, 0, 2},
                            .intensity = color * 8.0f,
                            .range = 100,
                            .cast_shadows = true};
  };
  scene_.local_lights = {light(-0.6f, {1, 0, 0}), light(0, {0, 1, 0}),
                         light(0.6f, {0, 0, 1})};
  const auto lit = [&](int x) {
    const auto pixel = Render().at(x, 32);
    return std::tuple(pixel[0] > 60, pixel[1] > 60, pixel[2] > 60);
  };
  // The shadows are 0.6 units apart, each 0.4 wide.
  EXPECT_EQ(lit(51), std::tuple(false, true, true));
  EXPECT_EQ(lit(32), std::tuple(true, false, true));
  EXPECT_EQ(lit(12), std::tuple(true, true, false));
  EXPECT_EQ(lit(2), std::tuple(true, true, true));

  scene_.local_lights[1].cast_shadows = false;
  EXPECT_EQ(lit(32), std::tuple(true, true, true));
  scene_.objects[0].receive_shadows = false;
  EXPECT_EQ(lit(51), std::tuple(true, true, true));
}

TEST_F(LocalShadowTest, ReportsTooMany) {
  for (int i = 0; i < 50; ++i) {
    scene_.local_lights.push_back({.position = {0, 0, 2},
                                   .intensity = Vec3(0.01f),
                                   .range = 10,
                                   .cast_shadows = true});
  }
  Render();
  Render();
  EXPECT_EQ(renderer_->FindObject(scene_, 9, 9, 4, 4).status(), OkStatus());
  Render();
  const auto entries = log_->Entries();
  EXPECT_EQ(std::ranges::count(entries, "Too many lights have shadows",
                               &LogEntry::message),
            1);
}

// Even light from everywhere, so only occlusion makes a difference.
class OcclusionTest : public RendererTest {
 protected:
  void SetUp() override {
    RendererTest::SetUp();
    scene_.environment = {.hdri = {.id = white_, .path = ""},
                          .intensity = 0.5f,
                          .sky_visible = false};
    material_ = Add(Material{});
  }

  // How much of the light from all around is left, for each pixel.
  std::vector<float> Visibility(uint32_t size) {
    scene_.environment.occlusion = false;
    const Image without = Render(size);
    scene_.environment.occlusion = true;
    const Image with = Render(size);
    std::vector<float> result(with.pixels.size(), 1);
    for (size_t i = 0; i < result.size(); ++i) {
      if (without.pixels[i][0] == 0) continue;
      result[i] = Linear(with.pixels[i][0]) / Linear(without.pixels[i][0]);
    }
    return result;
  }
  // How many pixels occlusion changes.
  int CountDifferences(uint32_t size = 128, float tolerance = 0) {
    return static_cast<int>(std::ranges::count_if(
        Visibility(size),
        [&](float value) { return std::abs(value - 1) > tolerance; }));
  }
  static float Linear(uint8_t value) {
    return LinearFromSrgb(Vec3(static_cast<float>(value) / 255)).x;
  }
  void LookFrom(const Vec3& position, const Vec3& euler) {
    scene_.camera->view_from_world = glm::inverse(ComposeTrs(
        {.position = position, .rotation = QuatFromEulerDegrees(euler)}));
  }

  AssetId material_;
};

TEST_F(OcclusionTest, IsNoneOnConvexSurfaces) {
  // With and without antialiasing, at both resolutions, and with a size that
  // cannot be halved.
  for (const bool antialiasing : {false, true}) {
    StatusOr<std::unique_ptr<Renderer>> renderer = Create(antialiasing);
    ASSERT_EQ(renderer.status(), OkStatus());
    renderer_ = *std::move(renderer);
    for (const bool full : {false, true}) {
      scene_.environment.occlusion_full_resolution = full;
      for (const Projection projection :
           {Projection::kPerspective, Projection::kOrthographic}) {
        scene_.camera->settings.projection = projection;
        scene_.camera->settings.ortho_size = 3;
        scene_.objects.clear();
        AddObject(quad_, material_,
                  {.rotation = QuatFromEulerDegrees({-90, 0, 0}),
                   .scale = Vec3(1'000)});
        // Down to 3 degrees above the floor.
        for (const float angle : {90.0f, 50.0f, 20.0f, 3.0f}) {
          LookFrom({0, 2, 0}, {-angle, 25, 0});
          EXPECT_EQ(CountDifferences(127), 0)
              << antialiasing << full << static_cast<int>(projection) << ", "
              << angle;
        }
        // Stored normals are rounded, which may cost one step of brightness.
        for (const AssetId& mesh : {sphere_, box_}) {
          scene_.objects.clear();
          AddObject(mesh, material_, {.scale = Vec3(2)});
          LookFrom({3, 2, 3}, {-25, 45, 0});
          EXPECT_EQ(CountDifferences(127, 0.013f), 0)
              << antialiasing << full << static_cast<int>(projection);
        }
      }
    }
    EXPECT_EQ(renderer_->problem_count(), 0);
  }
}

TEST_F(OcclusionTest, MatchesTheFormulaBesideAStep) {
  // Seen from above: a floor, and a long step to the right of x = 0.
  scene_.environment.occlusion_radius = 10;
  AddObject(quad_, material_, {.scale = Vec3(4)});
  constexpr uint32_t kLarge = 512;
  for (const bool full : {false, true}) {
    scene_.environment.occlusion_full_resolution = full;
    for (const float height : {0.02f, 0.05f, 0.1f}) {
      scene_.objects.resize(1);
      AddObject(box_, material_,
                {.position = {1, 0, 0}, .scale = {2, 4, 2 * height}});
      const std::vector<float> visibility = Visibility(kLarge);
      for (const float distance : {0.02f, 0.05f, 0.1f}) {
        // The part of a hemisphere, weighted by the cosine, that an endless
        // wall leaves open.
        const float expected =
            0.5f + 0.5f * distance / std::hypot(distance, height);
        const auto x = static_cast<size_t>((1 - distance) / 2 * kLarge);
        float mean = 0;
        for (size_t y = 200; y < 300; ++y) {
          mean += visibility[y * kLarge + x] / 100;
        }
        // With few samples, some miss the edge, so it is a little lighter.
        EXPECT_GT(mean, expected - 0.01f) << height << ", " << distance;
        EXPECT_LT(mean, expected + (full ? 0.1f : 0.08f))
            << height << ", " << distance;
      }
    }
  }
}

TEST_F(OcclusionTest, IsEvenAlongAStep) {
  // The noise must cancel out, up to the last pixel of an odd size.
  AddObject(quad_, material_, {.scale = Vec3(8)});
  AddObject(box_, material_, {.position = {0, 2, 0}, .scale = {8, 4, 0.2f}});
  constexpr uint32_t kOdd = 255;
  const std::vector<float> near = Visibility(kOdd);
  float darkest = 1;
  for (size_t y = 0; y < kOdd; ++y) {
    // The blur has less to work with close to the edge.
    const auto row = std::span(near).subspan(y * kOdd + 48, kOdd - 96);
    const auto [low, high] = std::ranges::minmax(row);
    EXPECT_LT(high - low, 0.018f) << y;
    EXPECT_NEAR(near[y * kOdd + kOdd - 1], low, 0.15f) << y;
    darkest = std::min(darkest, low);
  }
  EXPECT_LT(darkest, 0.7f);
  // Without perspective, the distance of the camera does not matter.
  LookFrom({0, 0, 40}, {});
  const std::vector<float> far = Visibility(kOdd);
  for (size_t i = 0; i < near.size(); ++i) {
    ASSERT_NEAR(near[i], far[i], 0.02f) << i % kOdd << ", " << i / kOdd;
  }
}

TEST_F(OcclusionTest, FollowsItsSettings) {
  AddObject(quad_, material_, {.scale = Vec3(4)});
  AddObject(box_, material_, {.scale = {0.4f, 0.4f, 0.2f}});
  const auto darkest = [&] {
    const std::vector<float> visibility = Visibility(128);
    return *std::ranges::min_element(visibility);
  };
  Environment& environment = scene_.environment;
  const float normal = darkest();
  EXPECT_LT(normal, 0.8f);
  environment.occlusion_strength = 0.5f;
  EXPECT_NEAR(darkest(), (1 + normal) / 2, 0.02f);
  environment.occlusion_strength = 0;
  EXPECT_EQ(darkest(), 1);
  environment.occlusion_strength = 1;
  const int differences = CountDifferences();
  environment.occlusion_radius = 0.12f;
  EXPECT_LT(CountDifferences(), differences / 2);
  EXPECT_GT(CountDifferences(), 0);
  for (const float radius :
       {0.0f, -1.0f, std::numeric_limits<float>::infinity(),
        std::numeric_limits<float>::quiet_NaN()}) {
    environment.occlusion_radius = radius;
    EXPECT_EQ(CountDifferences(), 0) << radius;
  }
}

TEST_F(OcclusionTest, LeavesOtherLightAlone) {
  AddObject(quad_, material_, {.scale = Vec3(4)});
  AddObject(box_, material_, {.scale = Vec3(0.4f)});
  // Direct light.
  scene_.environment.intensity = 1e-6f;
  scene_.directional_lights = {
      {.illuminance = Vec3(kPi / 2), .cast_shadows = false}};
  EXPECT_EQ(CountDifferences(), 0);
  scene_.directional_lights.clear();
  scene_.environment.intensity = 0.5f;
  EXPECT_GT(CountDifferences(), 100);
  // Things without light, or that glow.
  const AssetId unlit = Add(Unlit(Vec3(0.5f)));
  scene_.objects[0].materials = {unlit};
  scene_.objects[1].materials = {unlit};
  EXPECT_EQ(CountDifferences(), 0);
}

TEST_F(OcclusionTest, NeedsSomethingCloseBy) {
  // A box in front of a wall, first touching it and then further away than the
  // radius. No dark seam may surround it.
  AddObject(quad_, material_, {.scale = Vec3(40)});
  AddObject(box_, material_, {.scale = Vec3(0.6f)});
  for (const Projection projection :
       {Projection::kPerspective, Projection::kOrthographic}) {
    scene_.camera->settings.projection = projection;
    scene_.objects[1].world_from_object =
        ComposeTrs({.position = {0, 0, 0.1f}, .scale = {0.6f, 0.6f, 0.2f}});
    EXPECT_GT(CountDifferences(), 100);
    scene_.objects[1].world_from_object =
        ComposeTrs({.position = {0, 0, 0.75f}, .scale = {0.6f, 0.6f, 0.2f}});
    EXPECT_EQ(CountDifferences(), 0) << static_cast<int>(projection);
  }
}

TEST_F(OcclusionTest, IgnoresWhatIsNotThere) {
  // In front of a wall: a cutout that is all hole, and glass.
  AddObject(quad_, material_, {.scale = Vec3(4)});
  Material hole;
  hole.base_color.a = 0;
  hole.alpha_mode = AlphaMode::kMask;
  AddObject(quad_, Add(hole), {.position = {0, 0, 0.1f}, .scale = Vec3(0.6f)});
  EXPECT_EQ(CountDifferences(), 0);
  Material glass;
  glass.base_color.a = 0.5f;
  glass.alpha_mode = AlphaMode::kBlend;
  scene_.objects[1].materials = {Add(glass)};
  EXPECT_EQ(CountDifferences(), 0);
  // A corner behind the glass darkens, but not the glass itself.
  AddObject(box_, material_, {.scale = {0.3f, 0.3f, 0.1f}});
  const Image with = Render(128);
  scene_.environment.occlusion = false;
  const Image without = Render(128);
  scene_.objects.erase(scene_.objects.begin() + 1);
  const Image without_glass = Render(128);
  scene_.environment.occlusion = true;
  const Image wall = Render(128);
  // Beside the box.
  constexpr int kX = 75;
  const float behind =
      Linear(without_glass.at(kX, 64)[0]) - Linear(wall.at(kX, 64)[0]);
  EXPECT_GT(behind, 0.02f);
  EXPECT_NEAR(Linear(without.at(kX, 64)[0]) - Linear(with.at(kX, 64)[0]),
              behind / 2, 0.01f);
}

TEST_F(RendererTest, OcclusionMatchesGolden) {
  const AssetId white = Add(Material{});
  AddObject(quad_, white,
            {.rotation = QuatFromEulerDegrees({-90, 0, 0}), .scale = Vec3(8)});
  AddObject(quad_, white, {.position = {0, 0, -1.5f}, .scale = Vec3(8)});
  AddObject(box_, white, {.position = {-0.9f, 0.4f, -1}, .scale = Vec3(0.8f)});
  AddObject(sphere_, white, {.position = {0.3f, 0.5f, -0.6f}});
  scene_.objects.back().world_from_object =
      ComposeTrs({.position = {0.3f, 0.5f, -0.6f}});
  // Stairs, and thin poles.
  for (int i = 0; i < 4; ++i) {
    const float step = static_cast<float>(i);
    AddObject(box_, white,
              {.position = {1.5f, 0.1f + 0.2f * step, -0.2f - 0.3f * step},
               .scale = {0.8f, 0.2f, 0.3f}});
    AddObject(box_, white,
              {.position = {-1.2f + 0.3f * step, 0.4f, 0.4f},
               .scale = {0.02f, 0.8f, 0.02f}});
  }
  scene_.camera = RenderCamera{
      .view_from_world = glm::inverse(
          ComposeTrs({.position = {0, 1.8f, 2.6f},
                      .rotation = QuatFromEulerDegrees({-28, 0, 0})})),
      .settings = {.tonemapper = Tonemapper::kNone}};
  scene_.environment = {.hdri = {.id = white_, .path = ""}, .intensity = 0.8f};
  ExpectMatchesGolden(Render(512), "occlusion");
}

TEST_F(RendererTest, ShadowsMatchGolden) {
  const AssetId white = Add(Material{});
  const AssetId red = Add({.base_color = {.r = 0.8f, .g = 0.15f, .b = 0.1f}});
  // On its back, the quad faces up.
  RenderObject& ground = AddObject(quad_, white);
  ground.world_from_object = ComposeTrs(
      {.rotation = QuatFromEulerDegrees({-90, 0, 0}), .scale = Vec3(400)});
  AddObject(box_, red, {.position = {-1.5f, 0.5f, 0}});
  AddObject(sphere_, white,
            {.position = {0.3f, 0.6f, 0.4f}, .scale = Vec3(1.2f)});
  // The farther up, the softer its shadow.
  AddObject(box_, white, {.position = {2, 2, -1}, .scale = {0.15f, 4, 0.15f}});
  for (int i = 0; i < 12; ++i) {
    AddObject(box_, i % 2 == 0 ? red : white,
              {.position = {static_cast<float>(i % 3) * 5 - 6, 1,
                            -4 - 7 * static_cast<float>(i)},
               .scale = {1, 2, 1}});
  }
  scene_.camera = RenderCamera{
      .view_from_world = glm::inverse(
          ComposeTrs({.position = {0.5f, 3, 6},
                      .rotation = QuatFromEulerDegrees({-22, 0, 0})})),
      .settings = {}};
  scene_.environment = {.intensity = 0.3f};
  scene_.directional_lights = {{.direction = glm::normalize(Vec3(-1, -1, 0.7f)),
                                .illuminance = Vec3(3),
                                .angular_size = 0.05f}};
  ExpectMatchesGolden(Render(512), "shadows");
}

TEST_F(RendererTest, LocalShadowsMatchGolden) {
  const AssetId white = Add(Material{});
  AddObject(quad_, white).world_from_object = ComposeTrs(
      {.rotation = QuatFromEulerDegrees({-90, 0, 0}), .scale = Vec3(20)});
  AddObject(quad_, white, {.position = {0, 0, -4}, .scale = Vec3(20)});
  for (int i = 0; i < 8; ++i) {
    const float angle = static_cast<float>(i) * kPi / 4;
    AddObject(i % 2 == 0 ? box_ : sphere_, white,
              {.position = {1.6f * std::cos(angle) - 1.2f, 0.35f,
                            1.6f * std::sin(angle)},
               .scale = Vec3(0.7f)});
  }
  AddObject(sphere_, white,
            {.position = {2.5f, 0.6f, -1}, .scale = Vec3(1.2f)});
  scene_.camera = RenderCamera{
      .view_from_world = glm::inverse(
          ComposeTrs({.position = {0.5f, 4, 6},
                      .rotation = QuatFromEulerDegrees({-32, 0, 0})})),
      .settings = {}};
  scene_.environment = {.intensity = 0.1f};
  scene_.local_lights = {{.position = {-1.2f, 1, 0},
                          .intensity = {6, 4, 2},
                          .range = 10,
                          .cast_shadows = true},
                         {.position = {5, 4, 2},
                          .intensity = {30, 50, 90},
                          .range = 15,
                          .cast_shadows = true,
                          .is_spot = true,
                          .direction = glm::normalize(Vec3(-2.5f, -3.4f, -3)),
                          .inner_angle = 0.3f,
                          .outer_angle = 0.4f}};
  ExpectMatchesGolden(Render(512), "local_shadows");
}

// ---- Overlay ---------------------------------------------------------------

TEST_F(RendererTest, OverlayHasExactColors) {
  AddObject(quad_, Add(Unlit({0.2f, 0.4f, 0.6f})));
  scene_.camera->settings.exposure = 1;
  scene_.camera->settings.tonemapper = Tonemapper::kNeutral;
  scene_.overlay.size = Vec2(16, 9);  // Is stretched to the target.
  const Vec3 behind(0.1f, 0.3f, 0.5f);
  const Vec3 front(0.9f, 0.6f, 0);
  // The upper half, and the lower right quarter half transparent before it.
  scene_.overlay.quads = {
      {.max = Vec2(16, 9), .color = {behind.r, behind.g, behind.b, 1}},
      {.min = Vec2(8, 4.5f),
       .max = Vec2(16, 9),
       .color = {front.r, front.g, front.b, 0.5f}}};
  const Image image = Render();
  ExpectColor(image, 0.25f, 0.25f, behind);
  ExpectColor(image, 0.75f, 0.25f, behind);
  ExpectColor(image, 0.25f, 0.75f, behind);
  ExpectColor(image, 0.75f, 0.75f, (behind + front) * 0.5f);
  ExpectColor(image, 0.52f, 0.52f, (behind + front) * 0.5f);
  ExpectColor(image, 0.48f, 0.52f, behind);
  EXPECT_EQ(image.at(kSize * 3 / 4, kSize * 3 / 4)[3], 255);
}

TEST_F(RendererTest, OverlayDrawsImagesAndGlyphs) {
  constexpr std::array<uint8_t, 4> kRed = {255, 0, 0, 255};
  constexpr std::array<uint8_t, 4> kGreen = {0, 255, 0, 255};
  constexpr std::array<uint8_t, 4> kBlue = {0, 0, 255, 255};
  constexpr std::array<uint8_t, 4> kClear = {255, 255, 255, 0};
  const AssetId image = AddTexture(2, {kRed, kGreen, kBlue, kClear}).texture.id;
  const AssetId missing = AssetId::Random();
  const auto atlas = std::make_shared<OverlayAtlas>(
      OverlayAtlas{.width = 2, .height = 1, .pixels = {255, 0}});
  scene_.overlay = {
      .size = Vec2(4, 4),
      .quads = {{.max = Vec2(4, 4), .color = {1, 1, 1, 1}},
                {.max = Vec2(2, 2), .color = {0.5f, 1, 1, 1}, .texture = image},
                {.min = Vec2(2, 0),
                 .max = Vec2(4, 2),
                 .uv_max = Vec2(2, 1),
                 .color = {0, 0, 0.5f, 1},
                 .is_glyph = true},
                {.min = Vec2(0, 2), .max = Vec2(2, 4), .texture = missing},
                // Only the left half of the picture, which is red over blue.
                {.min = Vec2(2, 2),
                 .max = Vec2(4, 4),
                 .uv_max = Vec2(0, 1),
                 .texture = image}},
      .atlas = atlas};
  Image result = Render();
  ExpectColor(result, 0.05f, 0.05f, {0.5f, 0, 0});
  ExpectColor(result, 0.45f, 0.05f, {0, 1, 0});
  ExpectColor(result, 0.05f, 0.45f, {0, 0, 1});
  ExpectColor(result, 0.45f, 0.45f, {1, 1, 1});
  ExpectColor(result, 0.52f, 0.25f, {0, 0, 0.5f});
  ExpectColor(result, 0.95f, 0.25f, {1, 1, 1});
  ExpectColor(result, 0.25f, 0.75f, {1, 0, 1});
  ExpectColor(result, 0.75f, 0.55f, {1, 0, 0});
  ExpectColor(result, 0.75f, 0.95f, {0, 0, 1});
  EXPECT_EQ(loads_[missing], 1);
  const AssetId later = AddTexture(1, {kRed}).texture.id;
  RenderScene next = scene_;
  next.overlay.quads = {{.max = Vec2(4, 4), .texture = later}};
  EXPECT_EQ(renderer_->Preload(next), OkStatus());
  EXPECT_EQ(loads_[later], 1);

  // A larger atlas with other shapes, then none, and no quads.
  scene_.overlay.atlas = std::make_shared<OverlayAtlas>(
      OverlayAtlas{.width = 4, .height = 1, .pixels = {0, 0, 255, 255}});
  result = Render();
  ExpectColor(result, 0.52f, 0.25f, {1, 1, 1});
  ExpectColor(result, 0.95f, 0.25f, {0, 0, 0.5f});
  scene_.overlay.atlas = nullptr;
  ExpectColor(Render(), 0.52f, 0.25f, {1, 1, 1});
  scene_.overlay = {};
  ExpectColor(Render(), 0.25f, 0.25f, {0, 0, 0});
}

TEST_F(RendererTest, MatchesGolden) {
  // Metallic from left to right in the upper row, and not in the lower one,
  // with rising roughness.
  for (int row = 0; row < 2; ++row) {
    for (int i = 0; i < 5; ++i) {
      AddObject(
          sphere_,
          Add({.base_color = row == 0 ? Color{.r = 1, .g = 0.77f, .b = 0.34f}
                                      : Color{.r = 0.8f, .g = 0.1f, .b = 0.1f},
               .metallic = row == 0 ? 1.0f : 0.0f,
               .roughness = static_cast<float>(i) / 4}),
          {.position = {static_cast<float>(i) - 2, row == 0 ? 0.55f : -0.55f,
                        0},
           .scale = Vec3(0.9f)});
    }
  }
  scene_.camera =
      RenderCamera{.view_from_world = ComposeTrs({.position = {0, 0, -5}}),
                   .settings = {.fov = 0.95f}};
  scene_.environment = {};
  scene_.directional_lights = {
      {.direction = glm::normalize(Vec3(-1, -1, -1)), .illuminance = Vec3(3)}};
  scene_.local_lights = {
      {.position = {-2.5f, 0, 1}, .intensity = Vec3(0.5f, 1, 4), .range = 6}};
  ExpectMatchesGolden(Render(512), "materials");
}

// ---- Tools -----------------------------------------------------------------

TEST_F(RendererTest, DrawsLines) {
  // At the left in front of a surface, at the right behind it. The picture is
  // two units high, and its black has noise of 1.
  AddObject(quad_, Add(Unlit(Vec3(0))), {.scale = Vec3(2)});
  scene_.lines = {{.from = {-0.49f, -0.5f, 1},
                   .to = {-0.49f, 0.5f, 1},
                   .color = {.g = 0, .b = 0}},
                  {.from = {0.51f, -0.5f, -1},
                   .to = {0.51f, 0.5f, -1},
                   .color = {.g = 0, .b = 0}}};
  const Image image = Render(100);
  const auto most = [&](int first, int y) {
    int result = 0;
    for (int x = first; x < first + 50; ++x) {
      result = std::max<int>(result, image.at(x, y)[0]);
      EXPECT_LE(image.at(x, y)[1], 1);
    }
    return result;
  };
  EXPECT_GT(most(0, 50), 240);
  EXPECT_NEAR(most(50, 50), SrgbFromLinear(0.25f) * 255, 2);
  // They end.
  EXPECT_LE(most(0, 20), 1);
  EXPECT_LE(most(0, 80), 1);
  // As wide as they should be.
  int lit = 0;
  for (int x = 0; x < 50; ++x) lit += image.at(x, 50)[0] > 1 ? 1 : 0;
  EXPECT_GE(lit, 1);
  EXPECT_LE(lit, 3);

  // With one sample for each pixel.
  StatusOr<std::unique_ptr<Renderer>> simple = Create(false);
  ASSERT_EQ(simple.status(), OkStatus());
  renderer_ = *std::move(simple);
  const Image other = Render(100);
  for (int x = 0; x < 100; ++x) {
    EXPECT_NEAR(other.at(x, 50)[0], image.at(x, 50)[0], 2) << x;
  }
}

TEST_F(RendererTest, LinesCanPassTheCamera) {
  scene_.camera->settings.projection = Projection::kPerspective;
  scene_.camera->settings.fov = 1.5f;
  // From behind the camera, below it, to the middle.
  scene_.lines = {
      {.from = {0, -1, 20}, .to = {0, 0, -1000}, .color = {.r = 0, .b = 0}}};
  const Image image = Render(100);
  const auto is_lit = [&](int y) {
    return std::max(image.at(49, y)[1], image.at(50, y)[1]) > 100;
  };
  EXPECT_TRUE(is_lit(98));
  EXPECT_TRUE(is_lit(60));
  EXPECT_FALSE(is_lit(40));
  // Starting exactly beside the camera, where a place has no pixel.
  RenderLine& line = scene_.lines[0];
  line.from = {0, -1, 5};
  for (int i = 0; i < 2; ++i) {
    const Image other = Render(100);
    EXPECT_GT(std::max(other.at(49, 98)[1], other.at(50, 98)[1]), 100) << i;
    std::swap(line.from, line.to);
  }
  // Entirely behind it.
  line = {.from = {0, -1, 20}, .to = {0, 0, 6}, .color = {.r = 0, .b = 0}};
  const Image nothing = Render(100);
  for (const Image::Pixel& pixel : nothing.pixels) ASSERT_LE(pixel[1], 1);
}

TEST_F(RendererTest, FindsObjects) {
  const AssetId plain = Add(Unlit(Vec3(1)));
  // Its left half has no color.
  Material masked = Unlit(Vec3(1));
  masked.base_color_texture =
      AddTexture(2, {{0, 0, 0, 0}, {255, 255, 255, 255}});
  masked.alpha_mode = AlphaMode::kMask;
  masked.double_sided = true;
  Material glass = Unlit(Vec3(1), 0.1f);
  glass.alpha_mode = AlphaMode::kBlend;
  scene_.camera->settings.ortho_size = 2;
  // From the left: plain, masked in front of plain, and glass. Below: mirrored.
  AddObject(quad_, plain, {.position = {-1.5f, 1, 0}});
  AddObject(quad_, plain, {.position = {0, 1, -1}});
  AddObject(quad_, Add(masked), {.position = {0, 1, 0}});
  AddObject(quad_, Add(glass), {.position = {1.5f, 1, 0}});
  AddObject(sphere_, plain, {.position = {-1, -1, 0}, .scale = {-1, 1, 1}});
  Render();  // Loads everything.

  const auto find = [&](float x, float y) {
    const auto pixel = [](float place, float size) {
      return static_cast<uint32_t>((place / 4 + 0.5f) * size);
    };
    const auto found =
        renderer_->FindObject(scene_, 400, 400, pixel(x, 400), pixel(-y, 400));
    EXPECT_EQ(found.status(), OkStatus());
    return found.ok() && *found ? static_cast<int>(**found) : -1;
  };
  EXPECT_EQ(find(-1.5f, 1), 0);
  EXPECT_EQ(find(-0.25f, 1), 1);  // Through the hole.
  EXPECT_EQ(find(0.25f, 1), 2);
  EXPECT_EQ(find(1.5f, 1), 3);
  EXPECT_EQ(find(-1, -1), 4);
  EXPECT_EQ(find(-0.55f, -1), 4);
  EXPECT_EQ(find(-0.45f, -1), -1);
  EXPECT_EQ(find(1, -1), -1);
  // Edges are where the picture has them.
  EXPECT_EQ(find(-1.99f, 1.49f), 0);
  EXPECT_EQ(find(-1.99f, 1.51f), -1);

  // The next picture is as before.
  const Image before = Render();
  find(0, 1);
  EXPECT_EQ(Render().pixels, before.pixels);

  // Outside the picture there is nothing, even if an object goes on there.
  AddObject(quad_, plain, {.position = {0, 0, 2}, .scale = Vec3(100)});
  EXPECT_EQ(*renderer_->FindObject(scene_, 10, 10, 9, 9), 5);
  EXPECT_EQ(*renderer_->FindObject(scene_, 10, 10, 10, 0), std::nullopt);
  EXPECT_EQ(*renderer_->FindObject(scene_, 10, 10, 0, 10), std::nullopt);
  EXPECT_FALSE(renderer_->FindObject(scene_, 0, 10, 0, 0).ok());
  scene_.camera.reset();
  EXPECT_EQ(renderer_->FindObject(scene_, 10, 10, 0, 0).status().code(),
            StatusCode::kFailedPrecondition);
}

TEST_F(RendererTest, FindsWhatPerspectiveShows) {
  // Compares every eighth pixel with a picture in which each object has a
  // color of its own.
  scene_.camera = RenderCamera{
      .view_from_world = glm::inverse(
          ComposeTrs({.position = {1, 2, 4},
                      .rotation = QuatFromEulerDegrees(Vec3(-20, 15, 0))})),
      .settings = {.fov = 1, .tonemapper = Tonemapper::kNone}};
  for (int i = 0; i < 12; ++i) {
    const auto x = static_cast<float>(i % 4) - 1.5f;
    const int row = i / 4;
    const auto z = static_cast<float>(-row);
    AddObject(sphere_,
              Add(Unlit(Vec3(
                  LinearFromSrgb(Vec3(static_cast<float>(i + 1) * 20 / 255))))),
              {.position = {x, 0, z}, .scale = Vec3(1.2f)});
  }
  const uint32_t width = 320;
  const uint32_t height = 200;
  const auto image = renderer_->RenderImage(scene_, width, height);
  ASSERT_EQ(image.status(), OkStatus());
  int wrong = 0;
  int found = 0;
  for (uint32_t y = 4; y < height; y += 8) {
    for (uint32_t x = 4; x < width; x += 8) {
      const auto object = renderer_->FindObject(scene_, width, height, x, y);
      ASSERT_EQ(object.status(), OkStatus());
      const int shown = image->pixels[y * width + x][0];
      const int expected = *object ? (static_cast<int>(**object) + 1) * 20 : 0;
      wrong += std::abs(shown - expected) > 2 ? 1 : 0;
      found += *object ? 1 : 0;
    }
  }
  EXPECT_GT(found, 100);
  EXPECT_LE(wrong, 15);  // At edges, a pixel can be of two colors.
}

// ---- Canvas ----------------------------------------------------------------

class CanvasTest : public RendererTest {
 protected:
  void SetUp() override {
    RendererTest::SetUp();
    canvas_.size = Vec2(4, 4);
  }

  CanvasDraw& AddRect(const Vec2& min, const Vec2& max, uint32_t color,
                      CanvasSource source = {}) {
    const auto first = static_cast<uint32_t>(canvas_.vertices.size());
    canvas_.vertices.push_back({min, {0, 0}, color});
    canvas_.vertices.push_back({{max.x, min.y}, {1, 0}, color});
    canvas_.vertices.push_back({{min.x, max.y}, {0, 1}, color});
    canvas_.vertices.push_back({max, {1, 1}, color});
    const auto first_index = static_cast<uint32_t>(canvas_.indices.size());
    for (const uint32_t index : {0u, 1u, 2u, 2u, 1u, 3u}) {
      canvas_.indices.push_back(first + index);
    }
    return canvas_.draws.emplace_back(CanvasDraw{.clip_min = Vec2(0),
                                                 .clip_max = canvas_.size,
                                                 .source = std::move(source),
                                                 .first_index = first_index,
                                                 .index_count = 6});
  }

  Image Draw(uint32_t width = 8, uint32_t height = 8) {
    StatusOr<RenderedImage> image =
        renderer_->RenderCanvasImage(canvas_, width, height);
    EXPECT_EQ(image.status(), OkStatus());
    if (!image.ok()) return {};
    return {.width = static_cast<int>(width),
            .height = static_cast<int>(height),
            .pixels = std::move(image->pixels)};
  }

  static std::shared_ptr<const CanvasImage> Picture(
      uint32_t width, std::vector<uint32_t> pixels) {
    const auto height = static_cast<uint32_t>(pixels.size()) / width;
    return std::make_shared<const CanvasImage>(CanvasImage{
        .width = width, .height = height, .pixels = std::move(pixels)});
  }

  static constexpr Image::Pixel kBlack = {0, 0, 0, 255};
  Canvas canvas_;
};

TEST_F(CanvasTest, PlacesTriangles) {
  AddRect({1, 0}, {3, 2}, 0xff302010);
  AddRect({2, 1}, {4, 4}, 0xff0000ff).clip_max = Vec2(4, 3);
  const Image image = Draw();
  const Image::Pixel first = {0x10, 0x20, 0x30, 255};
  const Image::Pixel second = {255, 0, 0, 255};
  for (int y = 0; y < 8; ++y) {
    for (int x = 0; x < 8; ++x) {
      const Image::Pixel expected = x >= 4 && y >= 2 && y < 6  ? second
                                    : x >= 2 && x < 6 && y < 4 ? first
                                                               : kBlack;
      EXPECT_EQ(image.at(x, y), expected) << x << ", " << y;
    }
  }
}

TEST_F(CanvasTest, Blends) {
  AddRect({0, 0}, {4, 4}, 0xffffffff);
  AddRect({0, 0}, {4, 4}, 0x80000000);
  // Half of the light.
  EXPECT_NEAR(Draw().at(3, 3)[0], SrgbFromLinear(1 - 128 / 255.f) * 255, 1);
}

TEST_F(CanvasTest, ShowsImages) {
  AddRect({0, 0}, {4, 4}, 0xffffffff,
          Picture(2, {0xff0000ff, 0xff00ff00, 0xffff0000, 0xff804020}));
  const Image image = Draw(2, 2);
  EXPECT_EQ(image.at(0, 0), (Image::Pixel{255, 0, 0, 255}));
  EXPECT_EQ(image.at(1, 0), (Image::Pixel{0, 255, 0, 255}));
  EXPECT_EQ(image.at(0, 1), (Image::Pixel{0, 0, 255, 255}));
  EXPECT_EQ(image.at(1, 1), (Image::Pixel{0x20, 0x40, 0x80, 255}));

  // Another one, multiplied with the color.
  canvas_.draws[0].source = Picture(1, {0xffffffff});
  for (CanvasVertex& vertex : canvas_.vertices) vertex.color = 0xff0000ff;
  EXPECT_EQ(Draw(2, 2).at(1, 1), (Image::Pixel{255, 0, 0, 255}));

  // Those that make no sense are left out.
  for (const auto& wrong :
       {std::shared_ptr<const CanvasImage>(),
        std::make_shared<const CanvasImage>(),
        std::make_shared<const CanvasImage>(CanvasImage{2, 2, {0xffffffff}})}) {
    canvas_.draws[0].source = wrong;
    EXPECT_EQ(Draw(2, 2).at(0, 0), kBlack);
  }
}

TEST_F(CanvasTest, ShowsAssets) {
  const TextureSlot slot = AddTexture(1, {{0, 255, 0, 255}});
  AddRect({0, 0}, {4, 4}, 0xffffffff, slot.texture.id);
  EXPECT_EQ(Draw().at(3, 3), (Image::Pixel{0, 255, 0, 255}));
}

TEST_F(CanvasTest, ShowsScenes) {
  AddObject(sphere_, Add(Unlit(Vec3(1, 0.5f, 0.2f))));
  RenderScene other = scene_;
  other.objects[0].materials = {Add(Unlit(Vec3(0, 0, 1)))};
  RenderScene blind = scene_;
  blind.camera.reset();
  const Image alone = Render(64);

  canvas_.size = Vec2(192, 128);
  canvas_.views = {{scene_, 64, 64},
                   {other, 32, 32},
                   {blind, 16, 16},
                   {scene_, 0, 5},
                   {scene_, 9000, 1}};
  AddRect({0, 0}, {64, 64}, 0xffffffff, CanvasViewIndex{0});
  AddRect({64, 0}, {96, 32}, 0xffffffff, CanvasViewIndex{1});
  AddRect({0, 64}, {192, 128}, 0xffffffff);
  for (size_t i = 2; i < 6; ++i) {
    const float x = static_cast<float>(i) * 16;
    AddRect({x, 64}, {x + 16, 80}, 0xffffffff, CanvasViewIndex{i});
  }
  // More than once, because the targets are used again.
  for (int i = 0; i < 2; ++i) {
    const Image image = Draw(192, 128);
    for (int y = 0; y < 64; ++y) {
      for (int x = 0; x < 64; ++x) {
        ASSERT_EQ(image.at(x, y), alone.at(x, y)) << x << ", " << y;
      }
    }
    EXPECT_EQ(image.at(80, 16), (Image::Pixel{0, 0, 255, 255}));
    EXPECT_EQ(image.at(65, 1), kBlack);
    EXPECT_EQ(image.at(40, 70), kBlack);  // No camera.
    // Neither the views without a usable size nor the one that is missing.
    for (const int x : {56, 72, 88}) {
      EXPECT_EQ(image.at(x, 70), (Image::Pixel{255, 255, 255, 255}));
    }
  }
}

TEST_F(CanvasTest, SurvivesEmptyAndStrangeOnes) {
  EXPECT_EQ(Draw().at(0, 0), kBlack);
  const float nan = std::nanf("");
  CanvasDraw& draw = AddRect({0, 0}, {4, 4}, 0xffffffff);
  draw.clip_min = Vec2(-1e30f);
  draw.clip_max = Vec2(1e30f);
  EXPECT_EQ(Draw().at(7, 7)[0], 255);
  canvas_.draws[0].clip_max = Vec2(0);
  EXPECT_EQ(Draw().at(0, 0), kBlack);
  canvas_.draws[0].clip_max = Vec2(nan);
  Draw();
  canvas_.size = Vec2(nan, 4);
  EXPECT_EQ(Draw().at(0, 0), kBlack);
  canvas_.size = Vec2(0);
  EXPECT_EQ(Draw().at(0, 0), kBlack);

  EXPECT_EQ(renderer_->RenderCanvasImage(canvas_, 0, 5).status().code(),
            StatusCode::kInvalidArgument);
  EXPECT_EQ(renderer_->RenderCanvasImage(canvas_, 5, kMaxRenderSize + 1)
                .status()
                .code(),
            StatusCode::kInvalidArgument);
}

}  // namespace
}  // namespace moengine
