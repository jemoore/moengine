// Imports real glTF files and draws them. The pictures are compared with those
// in engine/renderer/tests/golden/gltf/.

#include <gtest/gtest.h>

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

  constexpr uint32_t kSize = 256;
  StatusOr<RenderedImage> image = renderer_->RenderImage(scene, kSize, kSize);
  ASSERT_EQ(image.status(), OkStatus());
  EXPECT_EQ(renderer_->problem_count(), 0);
  // Not every platform accepts all characters in file names.
  std::string name = "gltf/";
  for (const char* c = GetParam().model; *c != 0; ++c) {
    if (static_cast<unsigned char>(*c) < 128) name += *c;
  }
  ExpectMatchesGolden(
      {.width = kSize, .height = kSize, .pixels = std::move(image->pixels)},
      name.c_str());
}

INSTANTIATE_TEST_SUITE_P(Khronos, GltfSamplesPictureTest,
                         testing::ValuesIn(kGltfSamples));

}  // namespace
}  // namespace moengine
