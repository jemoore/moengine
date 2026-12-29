#include "moengine/renderer/renderer.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <glm/gtc/packing.hpp>
#include <map>
#include <memory>
#include <numbers>
#include <string>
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
    return Renderer::Create(
        {.logger = &logger_,
         .load_asset = [this](const AssetId& id) -> StatusOr<std::string> {
           ++loads_[id];
           const auto it = files_.find(id);
           if (it != files_.end()) return it->second;
           return Status(StatusCode::kNotFound, "no such asset");
         },
         .vulkan_library = TestVulkanLibrary(),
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
  AssetId white_;
};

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

}  // namespace
}  // namespace moengine
