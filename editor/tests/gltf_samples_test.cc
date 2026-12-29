// Imports real glTF files and compares a description of the result with
// `gltf_samples/<model>.txt`. To update these files after an intended change,
// set MOENGINE_UPDATE_GOLDENS=1, and review what is different.

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/assets/material.h"
#include "moengine/assets/mesh.h"
#include "moengine/assets/texture.h"
#include "moengine/editor/asset_pipeline.h"
#include "moengine/editor/gltf_importer.h"
#include "moengine/editor/texture_importer.h"
#include "moengine/reflect/fields.h"
#include "temp_dir.h"

namespace moengine {
namespace {

struct Sample {
  const char* model;
  const char* file;
};

// How GoogleTest prints it, for example in ctest.
void PrintTo(const Sample& sample, std::ostream* out) { *out << sample.model; }

// Platforms may round the last digits differently.
double Rounded(double value) {
  const double result = std::round(value * 1000) / 1000;
  return result == 0 ? 0 : result;  // No -0.
}

std::string Describe(const Vec3& value) {
  return std::format("({}, {}, {})", Rounded(value.x), Rounded(value.y),
                     Rounded(value.z));
}

class GltfSamplesTest : public testing::TestWithParam<Sample> {
 protected:
  GltfSamplesTest() { RegisterMaterialTypes(types_); }

  // With rounded numbers, and with keys instead of the IDs of assets.
  std::string Describe(const Json& json) const {
    if (json.is_number()) {
      return std::format("{}", Rounded(json.get<double>()));
    }
    if (json.is_string()) {
      const auto key = keys_.find(json.get<std::string>());
      return key == keys_.end() ? json.dump() : key->second;
    }
    if (json.is_object() && json.size() == 1 && json.contains("id")) {
      return Describe(json["id"]);
    }
    if (!json.is_structured()) return json.dump();
    std::string result;
    for (const auto& [name, value] : json.items()) {
      if (!result.empty()) result += ", ";
      if (json.is_object()) result += name + ": ";
      result += Describe(value);
    }
    return json.is_object() ? "{" + result + "}" : "[" + result + "]";
  }

  std::string DescribePrefab(std::string_view file) const {
    const auto text =
        DecodeCookedFile(file, AssetType::kPrefab, kCookedPrefabVersion);
    EXPECT_EQ(text.status(), OkStatus());
    const auto json = ParseJson(*text);
    EXPECT_EQ(json.status(), OkStatus());
    std::string result = "prefab\n";
    std::map<std::string, size_t> depths;
    for (const Json& entity : (*json)["entities"]) {
      const Json& parent = entity["parent"];
      const size_t depth =
          parent.is_null() ? 1 : depths.at(parent.get<std::string>()) + 1;
      depths[entity["id"].get<std::string>()] = depth;
      result += std::string(depth * 2, ' ') + entity["name"].dump() + "\n";
      if (!entity.contains("components")) continue;
      for (const auto& [name, value] : entity["components"].items()) {
        result += std::string(depth * 2 + 4, ' ') + name + " " +
                  Describe(value) + "\n";
      }
    }
    return result;
  }

  static std::string DescribeMesh(const std::string& key,
                                  std::string_view file) {
    const auto mesh = DecodeMesh(file);
    EXPECT_EQ(mesh.status(), OkStatus());
    std::string result =
        std::format("{}: {} vertices\n", key, mesh->vertices.size());
    for (const Submesh& submesh : mesh->submeshes) {
      double area = 0;
      // Triangles whose front is on the side of their normals. Those without an
      // area have no front, only rounding errors that differ between CPUs.
      int facing = 0;
      Vec3 normal(0);
      Vec3 tangent(0);
      Vec2 uv(0);
      Vec3 color(0);
      for (uint32_t i = 0; i < submesh.index_count; i += 3) {
        const auto corner = [&](uint32_t k) -> const Vertex& {
          return mesh->vertices[mesh->indices[submesh.first_index + i + k]];
        };
        const Vec3 cross = glm::cross(corner(1).position - corner(0).position,
                                      corner(2).position - corner(0).position);
        area += double{glm::length(cross)} / 2;
        const Vec3 sum = corner(0).normal + corner(1).normal + corner(2).normal;
        const float longest =
            std::max({glm::distance(corner(0).position, corner(1).position),
                      glm::distance(corner(1).position, corner(2).position),
                      glm::distance(corner(2).position, corner(0).position)});
        const bool has_area = glm::length(cross) > 1e-5f * longest * longest;
        facing += has_area && glm::dot(cross, sum) > 0 ? 1 : 0;
        for (uint32_t k = 0; k < 3; ++k) {
          const Vertex& vertex = corner(k);
          EXPECT_NEAR(glm::length(vertex.normal), 1, 1e-4f);
          EXPECT_NEAR(glm::length(Vec3(vertex.tangent)), 1, 1e-4f);
          EXPECT_NEAR(glm::dot(vertex.normal, Vec3(vertex.tangent)), 0, 1e-3f);
          normal += vertex.normal;
          tangent += Vec3(vertex.tangent);
          uv += vertex.uv[0];
          color += Vec3(vertex.color[0], vertex.color[1], vertex.color[2]) /
                   65535.0f;
        }
      }
      const auto count = static_cast<float>(submesh.index_count);
      const uint32_t triangles = submesh.index_count / 3;
      result += std::format(
          "  slot {}: {} triangles, {} face their normals, area {}\n",
          submesh.material_slot, triangles, facing, Rounded(area));
      result += std::format("    bounds {} to {}\n",
                            moengine::Describe(submesh.bounds.min),
                            moengine::Describe(submesh.bounds.max));
      result += std::format(
          "    averages: normal {}, tangent {}, uv ({}, {}), color {}\n",
          moengine::Describe(normal / count),
          moengine::Describe(tangent / count), Rounded(uv.x / count),
          Rounded(uv.y / count), moengine::Describe(color / count));
    }
    return result;
  }

  std::string DescribeMaterial(const std::string& key,
                               std::string_view file) const {
    const auto material = DecodeMaterial(types_, file);
    EXPECT_EQ(material.status(), OkStatus());
    const auto fields = GetFields(*types_.Find<Material>(), &*material,
                                  FieldSelection::kChanged);
    EXPECT_EQ(fields.status(), OkStatus());
    std::string result = key + "\n";
    for (const auto& [name, value] : fields->items()) {
      result += "  " + name + ": " + Describe(value) + "\n";
    }
    return result;
  }

  static std::string DescribeTexture(const std::string& key,
                                     std::string_view file) {
    const auto texture = DecodeTexture(file);
    EXPECT_EQ(texture.status(), OkStatus());
    return std::format(
        "{}: {} x {}, {}\n", key, texture->width, texture->height,
        texture->format == TextureFormat::kRgba8Srgb ? "sRGB" : "linear");
  }

  std::string Import(const FileSystem& files, const Sample& sample) {
    const std::string path = std::string(sample.model) + "/" + sample.file;
    const auto source = files.ReadFile(path);
    EXPECT_EQ(source.status(), OkStatus());
    if (!source.ok()) return "";
    const Json settings = Json::object();
    ImportContext context(files, AssetId::Random(), path, *source, settings);
    const auto imported = GltfImporter().Import(context);
    if (!imported.ok()) return imported.status().ToString() + "\n";

    std::string result;
    for (const std::string& warning : imported->warnings) {
      result += "warning: " + warning + "\n";
    }
    std::vector<ImportedAsset> assets = imported->assets;
    std::ranges::sort(assets, {}, &ImportedAsset::key);
    for (const ImportedAsset& asset : assets) {
      keys_[context.IdOf(asset.key).ToString()] = asset.key;
    }
    for (const auto& [key, type, file] : assets) {
      if (type == AssetType::kPrefab) result += DescribePrefab(file);
      if (type == AssetType::kMesh) result += DescribeMesh(key, file);
      if (type == AssetType::kMaterial) result += DescribeMaterial(key, file);
      if (type == AssetType::kTexture) result += DescribeTexture(key, file);
    }
    return result;
  }

  TypeRegistry types_;
  std::map<std::string, std::string> keys_;  // By ID.
};

TEST_P(GltfSamplesTest, ImportsAsExpected) {
  const Sample& sample = GetParam();
  const FileSystem files = *FileSystem::Open(MOENGINE_GLTF_SAMPLES_DIRECTORY);
  const std::string golden_path = std::string(sample.model) + ".txt";
  const std::string actual = Import(files, sample);
  if (std::getenv("MOENGINE_UPDATE_GOLDENS")) {
    ASSERT_EQ(files.WriteFile(golden_path, actual), OkStatus());
    std::cout << "Updated " << golden_path << "\n";
    return;
  }
  const auto golden = files.ReadFile(golden_path);
  ASSERT_EQ(golden.status(), OkStatus());
  EXPECT_EQ(actual, *golden);
}

TEST(GltfSamplesPipelineTest, SecondImportDoesNoWork) {
  const TempDir dir;
  std::filesystem::copy(MOENGINE_GLTF_SAMPLES_DIRECTORY, dir.path() / "assets",
                        std::filesystem::copy_options::recursive);
  const FileSystem files = *FileSystem::Open(dir.path());
  // The second one is like closing the editor and opening it again.
  size_t count = 0;
  for (const bool is_first : {true, false}) {
    AssetPipeline pipeline(files);
    pipeline.AddImporter(std::make_unique<GltfImporter>());
    pipeline.AddImporter(std::make_unique<TextureImporter>());
    const auto report = pipeline.Refresh();
    ASSERT_EQ(report.status(), OkStatus());
    for (const AssetProblem& problem : report->problems) {
      EXPECT_FALSE(problem.is_error) << problem.path << ": " << problem.message;
    }
    if (is_first) {
      EXPECT_GT(report->imported.size(), 25);
      count = pipeline.List().size();
      EXPECT_GT(count, 100);
    } else {
      EXPECT_THAT(report->imported, testing::IsEmpty());
      EXPECT_EQ(pipeline.List().size(), count);
    }
  }
}

INSTANTIATE_TEST_SUITE_P(
    Khronos, GltfSamplesTest,
    testing::Values(
        Sample{"BoxInterleaved", "BoxInterleaved.glb"},
        Sample{"BoxVertexColors", "BoxVertexColors.glb"},
        Sample{"Cameras", "Cameras.gltf"},
        Sample{"EmissiveStrengthTest", "EmissiveStrengthTest.glb"},
        Sample{"MeshPrimitiveModes", "MeshPrimitiveModes.gltf"},
        Sample{"MeshoptCubeTest", "MeshoptCubeTest.gltf"},
        Sample{"MetalRoughSpheresNoTextures",
               "MetalRoughSpheresNoTextures.glb"},
        Sample{"MultipleScenes", "MultipleScenes.gltf"},
        Sample{"NegativeScaleTest", "NegativeScaleTest.glb"},
        Sample{"OrientationTest", "OrientationTest.glb"},
        Sample{"PointLightIntensityTest", "PointLightIntensityTest.glb"},
        Sample{"SimpleMeshes", "SimpleMeshes.gltf"},
        Sample{"SimpleMorph", "SimpleMorph.gltf"},
        Sample{"SimpleSkin", "SimpleSkin.gltf"},
        Sample{"SimpleSparseAccessor", "SimpleSparseAccessor.gltf"},
        Sample{"SimpleTexture", "SimpleTexture.gltf"},
        Sample{"TextureCoordinateTest", "TextureCoordinateTest.glb"},
        Sample{"TextureEncodingTest", "TextureEncodingTest.glb"},
        Sample{"TextureSettingsTest", "TextureSettingsTest.glb"},
        Sample{"TextureTransformTest", "TextureTransformTest.gltf"},
        Sample{"Triangle", "Triangle.gltf"},
        Sample{"TriangleWithoutIndices", "TriangleWithoutIndices.gltf"},
        Sample{"Unicode❤♻Test", "Unicode❤♻Test.gltf"},
        Sample{"UnlitTest", "UnlitTest.glb"},
        Sample{"VertexColorTest", "VertexColorTest.glb"}));

}  // namespace
}  // namespace moengine
