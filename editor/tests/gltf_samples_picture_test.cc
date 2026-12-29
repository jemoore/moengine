// Imports real glTF files and draws them. The pictures are compared with those
// in engine/renderer/tests/golden/gltf/.

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>

#include "gltf_samples.h"
#include "image.h"
#include "moengine/assets/cooked_file.h"
#include "moengine/assets/mesh.h"
#include "moengine/core/file_system.h"
#include "moengine/editor/gltf_importer.h"
#include "moengine/renderer/components.h"
#include "moengine/renderer/render_scene.h"
#include "moengine/renderer/renderer.h"
#include "moengine/scene/prefab.h"
#include "test_gpu.h"

namespace moengine {
namespace {

// Averages blocks of `factor` pixels per side, as light.
Image Shrink(const RenderedImage& image, uint32_t factor) {
  const uint32_t width = image.width / factor;
  const uint32_t height = image.height / factor;
  Image result{.width = static_cast<int>(width),
               .height = static_cast<int>(height),
               .pixels = {}};
  for (uint32_t i = 0; i < width * height; ++i) {
    Vec3 sum(0);
    for (uint32_t j = 0; j < factor * factor; ++j) {
      const uint32_t x = i % width * factor + j % factor;
      const uint32_t y = i / width * factor + j / factor;
      const auto& pixel = image.pixels[size_t{y} * image.width + x];
      sum += LinearFromSrgb(Vec3(pixel[0], pixel[1], pixel[2]) / 255.0f);
    }
    const Vec3 color =
        SrgbFromLinear(sum / static_cast<float>(factor * factor)) * 255.0f;
    result.pixels.push_back({static_cast<uint8_t>(std::lround(color.x)),
                             static_cast<uint8_t>(std::lround(color.y)),
                             static_cast<uint8_t>(std::lround(color.z)), 255});
  }
  return result;
}

class GltfSamplesPictureTest : public testing::TestWithParam<GltfSample> {
 protected:
  void SetUp() override {
    logger_.AddSink(std::make_shared<ConsoleLogSink>());
    StatusOr<std::unique_ptr<Renderer>> renderer = Renderer::Create(
        {.logger = &logger_,
         .load_asset = [this](const AssetId& id) -> StatusOr<std::string> {
           const auto it = files_.find(id);
           if (it != files_.end()) return it->second;
           return Status(StatusCode::kNotFound, "no such asset");
         },
         .vulkan_library = TestVulkanLibrary(),
         .enable_validation = true});
    MO_SKIP_WITHOUT_GPU(renderer.status());
    renderer_ = *std::move(renderer);
    RegisterRendererComponents(components_);
  }

  // Fills `files_`, and returns the content of the prefab.
  std::string Import(const GltfSample& sample) {
    const FileSystem files = *FileSystem::Open(MOENGINE_GLTF_SAMPLES_DIRECTORY);
    const std::string path = std::string(sample.model) + "/" + sample.file;
    const auto source = files.ReadFile(path);
    EXPECT_EQ(source.status(), OkStatus());
    const Json settings = Json::object();
    ImportContext context(files, AssetId::Random(), path, *source, settings);
    const auto imported = GltfImporter().Import(context);
    EXPECT_EQ(imported.status(), OkStatus());
    std::string prefab;
    for (const auto& [key, type, file] : imported->assets) {
      if (type == AssetType::kPrefab) {
        prefab = *DecodeCookedFile(file, type, kCookedPrefabVersion);
      } else {
        files_[context.IdOf(key)] = file;
      }
    }
    return prefab;
  }

  Aabb Bounds(const RenderScene& scene) const {
    Aabb result;
    for (const RenderObject& object : scene.objects) {
      const auto mesh = DecodeMesh(files_.at(object.mesh));
      EXPECT_EQ(mesh.status(), OkStatus());
      for (const Submesh& submesh : mesh->submeshes) {
        result.Include(TransformAabb(submesh.bounds, object.world_from_object));
      }
    }
    return result;
  }

  Logger logger_;
  std::map<AssetId, std::string> files_;
  std::unique_ptr<Renderer> renderer_;
  ComponentRegistry components_;
};

TEST_P(GltfSamplesPictureTest, LooksAsExpected) {
  const std::string file = Import(GetParam());
  PrefabLibrary library(
      components_,
      [&](const AssetRef&) -> StatusOr<std::string> { return file; });
  const auto prefab = library.Load({.id = AssetId::Random(), .path = ""});
  ASSERT_EQ(prefab.status(), OkStatus());
  RenderScene scene = ExtractRenderScene(*(*prefab)->scene);
  ASSERT_FALSE(scene.objects.empty());

  // From the front, a little from the right and above.
  const Aabb bounds = Bounds(scene);
  const float radius = glm::length(bounds.Extents());
  constexpr float kFov = 0.6f;
  const Quat rotation = QuatFromEulerDegrees({-15, 20, 0});
  scene.camera = RenderCamera{
      .view_from_world = glm::inverse(ComposeTrs(
          {.position = bounds.Center() + rotation * Vec3(0, 0, radius * 3.2f),
           .rotation = rotation})),
      .settings = {.fov = kFov, .near_plane = radius * 0.1f}};
  scene.directional_lights.push_back(
      {.direction = glm::normalize(Vec3(-1, -2, -2)), .illuminance = Vec3(2)});

  // Gray models would hardly differ from the gray sky.
  scene.environment.sky_visible = false;

  // Every GPU has its own way of making textures smaller, which shows in thin
  // lines and small letters. So draw a large picture, where that hardly
  // happens, and make it smaller here.
  constexpr uint32_t kSize = 256;
  constexpr uint32_t kFactor = 4;
  const StatusOr<RenderedImage> image =
      renderer_->RenderImage(scene, kSize * kFactor, kSize * kFactor);
  ASSERT_EQ(image.status(), OkStatus());
  EXPECT_EQ(renderer_->problem_count(), 0);
  // Not every platform accepts all characters in file names.
  std::string name = "gltf/";
  for (const char* c = GetParam().model; *c != 0; ++c) {
    if (static_cast<unsigned char>(*c) < 128) name += *c;
  }
  ExpectMatchesGolden(Shrink(*image, kFactor), name.c_str());
}

INSTANTIATE_TEST_SUITE_P(Khronos, GltfSamplesPictureTest,
                         testing::ValuesIn(kGltfSamples));

}  // namespace
}  // namespace moengine
