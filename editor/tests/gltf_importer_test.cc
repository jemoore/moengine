#include "moengine/editor/gltf_importer.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "image_files.h"
#include "moengine/assets/binary.h"
#include "moengine/assets/material.h"
#include "moengine/assets/mesh.h"
#include "moengine/assets/texture.h"
#include "moengine/editor/asset_pipeline.h"
#include "moengine/renderer/components.h"
#include "moengine/scene/components.h"
#include "moengine/scene/scene_file.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::Contains;
using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

constexpr int kFloat = 5126;
constexpr int kUint16 = 5123;
constexpr int kUint8 = 5121;

// Assembles glTF files.
class GltfBuilder {
 public:
  GltfBuilder() {
    json = {{"asset", {{"version", "2.0"}}}, {"scene", 0}};
    json["scenes"] = Json::array({{{"nodes", Json::array({0})}}});
  }

  size_t AddView(const std::string& bytes) {
    while (buffer.size() % 4 != 0) buffer += '\0';
    json["bufferViews"].push_back({{"buffer", 0},
                                   {"byteOffset", buffer.size()},
                                   {"byteLength", bytes.size()}});
    buffer += bytes;
    return json["bufferViews"].size() - 1;
  }

  template <typename T>
  size_t AddAccessor(const std::vector<T>& values, const std::string& type,
                     int component_type, size_t components) {
    std::string bytes(values.size() * sizeof(T), '\0');
    std::memcpy(bytes.data(), values.data(), bytes.size());
    json["accessors"].push_back({{"bufferView", AddView(bytes)},
                                 {"componentType", component_type},
                                 {"count", values.size() / components},
                                 {"type", type}});
    return json["accessors"].size() - 1;
  }

  // A quad facing +Z with everything the mesh builder needs.
  Json QuadPrimitive() {
    const size_t position = AddAccessor<float>(
        {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}, "VEC3", kFloat, 3);
    json["accessors"][position]["min"] = {0, 0, 0};
    json["accessors"][position]["max"] = {1, 1, 0};
    const size_t normal = AddAccessor<float>(
        {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1}, "VEC3", kFloat, 3);
    const size_t uv =
        AddAccessor<float>({0, 1, 1, 1, 1, 0, 0, 0}, "VEC2", kFloat, 2);
    const size_t indices =
        AddAccessor<uint16_t>({0, 1, 2, 0, 2, 3}, "SCALAR", kUint16, 1);
    return {{"attributes",
             {{"POSITION", position}, {"NORMAL", normal}, {"TEXCOORD_0", uv}}},
            {"indices", indices}};
  }

  // One node with one mesh.
  void AddQuadMesh(const std::string& name = "Quad") {
    json["meshes"].push_back(
        {{"name", name}, {"primitives", Json::array({QuadPrimitive()})}});
    json["nodes"].push_back(
        {{"name", name}, {"mesh", json["meshes"].size() - 1}});
  }

  std::string Glb() const {
    Json all = json;
    if (!buffer.empty()) {
      all["buffers"] = Json::array({{{"byteLength", buffer.size()}}});
    }
    std::string text = all.dump();
    while (text.size() % 4 != 0) text += ' ';
    std::string binary = buffer;
    while (binary.size() % 4 != 0) binary += '\0';
    BinaryWriter writer;
    writer.Bytes("glTF");
    writer.U32(2);
    writer.U32(static_cast<uint32_t>(12 + 8 + text.size() +
                                     (binary.empty() ? 0 : 8 + binary.size())));
    writer.U32(static_cast<uint32_t>(text.size()));
    writer.Bytes("JSON");
    writer.Bytes(text);
    if (!binary.empty()) {
      writer.U32(static_cast<uint32_t>(binary.size()));
      writer.Bytes(std::string_view("BIN\0", 4));
      writer.Bytes(binary);
    }
    return writer.Take();
  }

  Json json;
  std::string buffer;
};

class GltfImporterTest : public testing::Test {
 protected:
  GltfImporterTest() {
    RegisterMaterialTypes(types_);
    RegisterRendererComponents(components_);
  }

  // The cooked files by key. Fails the test if the import does.
  std::map<std::string, std::string> Import(
      const std::string& source, const Json& settings = Json::object()) {
    ImportContext context(files_, id_, "assets/m/Tank.glb", source, settings);
    auto result = importer_.Import(context);
    EXPECT_EQ(result.status(), OkStatus());
    std::map<std::string, std::string> files;
    if (!result.ok()) return files;
    warnings_ = result->warnings;
    for (const ImportedAsset& asset : result->assets) {
      EXPECT_TRUE(files.emplace(asset.key, asset.file).second) << asset.key;
    }
    return files;
  }

  std::string ErrorOf(const std::string& source,
                      const Json& settings = Json::object()) {
    ImportContext context(files_, id_, "assets/m/Tank.glb", source, settings);
    return importer_.Import(context).status().ToString();
  }

  std::unique_ptr<Scene> PrefabOf(
      const std::map<std::string, std::string>& files) {
    const auto text = DecodeCookedFile(files.at(""), AssetType::kPrefab,
                                       kCookedPrefabVersion);
    EXPECT_EQ(text.status(), OkStatus());
    auto loaded = ParseScene(
        components_,
        // A prefab file is a scene file with one root and another name.
        std::string(*text).replace(text->find("moengine.prefab"), 15,
                                   "moengine.scene"));
    EXPECT_EQ(loaded.status(), OkStatus());
    return loaded.ok() ? std::move(loaded->scene) : nullptr;
  }

  Entity FindByName(const Scene& scene, const std::string& name) {
    for (const Entity entity : scene.InOrder()) {
      if (scene.TryGet<Name>(entity)->name == name) return entity;
    }
    ADD_FAILURE() << "no entity " << name;
    return kNullEntity;
  }

  TempDir dir_;
  FileSystem files_ = *FileSystem::Open(dir_.path());
  AssetId id_ = AssetId::Random();
  GltfImporter importer_;
  TypeRegistry types_;
  ComponentRegistry components_;
  std::vector<std::string> warnings_;
};

TEST_F(GltfImporterTest, ImportsAMesh) {
  GltfBuilder builder;
  builder.AddQuadMesh();
  const auto files = Import(builder.Glb());
  EXPECT_THAT(warnings_, IsEmpty());
  ASSERT_THAT(files, SizeIs(2));
  const auto mesh = DecodeMesh(files.at("mesh/Quad"));
  ASSERT_EQ(mesh.status(), OkStatus());
  EXPECT_THAT(mesh->vertices, SizeIs(4));
  EXPECT_THAT(mesh->indices, SizeIs(6));
  EXPECT_EQ(mesh->submeshes[0].bounds.max, Vec3(1, 1, 0));
  EXPECT_EQ(mesh->vertices[0].uv[0], Vec2(0, 1));

  const auto scene = PrefabOf(files);
  ASSERT_THAT(scene->Roots(), SizeIs(1));
  EXPECT_EQ(scene->TryGet<Name>(scene->Roots()[0])->name, "Tank");
  const auto* const renderer =
      scene->TryGet<MeshRenderer>(FindByName(*scene, "Quad"));
  ASSERT_NE(renderer, nullptr);
  EXPECT_EQ(renderer->mesh.id, ImportedAssetId(id_, "mesh/Quad"));
  ASSERT_THAT(renderer->materials, SizeIs(1));
  EXPECT_TRUE(renderer->materials[0].id.is_nil());
}

TEST_F(GltfImporterTest, ReadsFilesBesideTheSource) {
  GltfBuilder builder;
  builder.AddQuadMesh();
  builder.json["images"] = Json::array({{{"uri", "../t/wood%20a.png"}}});
  builder.json["textures"] = Json::array({{{"source", 0}}});
  builder.json["materials"] = Json::array(
      {{{"pbrMetallicRoughness", {{"baseColorTexture", {{"index", 0}}}}}}});
  builder.json["buffers"] = Json::array(
      {{{"uri", "tank.bin"}, {"byteLength", builder.buffer.size()}}});
  const std::string source = builder.json.dump();

  EXPECT_THAT(ErrorOf(source), HasSubstr("not_found"));
  ASSERT_EQ(files_.WriteFile("assets/m/tank.bin", builder.buffer), OkStatus());
  ASSERT_EQ(
      files_.WriteFile("assets/t/wood a.png", MakePng(2, 2, 3, "abcdefghijkl")),
      OkStatus());
  const auto files = Import(source);
  EXPECT_TRUE(files.contains("mesh/Quad"));
  EXPECT_THAT(files, SizeIs(4));

  ASSERT_EQ(files_.WriteFile("assets/m/tank.bin", "short"), OkStatus());
  EXPECT_THAT(ErrorOf(source), HasSubstr("shorter"));
  builder.json["buffers"][0]["uri"] = "../../../secret";
  EXPECT_THAT(ErrorOf(builder.json.dump()), HasSubstr("permission_denied"));
  builder.json["buffers"][0]["uri"] = "https://example.com/a.bin";
  EXPECT_THAT(ErrorOf(builder.json.dump()), HasSubstr("not a file beside"));
}

TEST_F(GltfImporterTest, ImportsMaterialsAndTextures) {
  GltfBuilder builder;
  builder.AddQuadMesh();
  const size_t view = builder.AddView(MakePng(4, 2, 3, std::string(24, 'x')));
  builder.json["images"] = Json::array(
      {{{"bufferView", view}, {"mimeType", "image/png"}, {"name", "Wood"}}});
  builder.json["samplers"] =
      Json::array({{{"wrapS", 33071}, {"wrapT", 33648}, {"magFilter", 9728}}});
  builder.json["textures"] =
      Json::array({{{"source", 0}}, {{"source", 0}, {"sampler", 0}}});
  builder.json["extensionsUsed"] = {"KHR_texture_transform",
                                    "KHR_materials_emissive_strength",
                                    "KHR_materials_unlit"};
  builder.json["materials"] = Json::array(
      {{{"name", "A"},
        {"pbrMetallicRoughness",
         {{"baseColorFactor", {0.5, 0.25, 1, 0.75}},
          {"metallicFactor", 0.5},
          {"roughnessFactor", 0.25},
          {"baseColorTexture", {{"index", 0}}},
          {"metallicRoughnessTexture", {{"index", 1}, {"texCoord", 1}}}}},
        {"normalTexture",
         {{"index", 0},
          {"scale", 2},
          {"extensions",
           {{"KHR_texture_transform",
             {{"offset", {1, 2}}, {"rotation", 0.5}, {"scale", {3, 4}}}}}}}},
        {"occlusionTexture", {{"index", 1}, {"strength", 0.5}}},
        {"emissiveFactor", {1, 0, 0.5}},
        {"alphaMode", "MASK"},
        {"alphaCutoff", 0.25},
        {"doubleSided", true},
        {"extensions",
         {{"KHR_materials_emissive_strength", {{"emissiveStrength", 5}}}}}},
       {{"name", "B"},
        {"alphaMode", "BLEND"},
        {"extensions", {{"KHR_materials_unlit", Json::object()}}}}});
  Json second = builder.QuadPrimitive();
  second["material"] = 0;
  Json third = second;
  third["material"] = 1;
  auto& primitives = builder.json["meshes"][0]["primitives"];
  primitives.push_back(second);
  primitives.push_back(third);
  primitives.push_back(second);

  const auto files = Import(builder.Glb(), {{"max_texture_size", 2}});
  EXPECT_THAT(warnings_, IsEmpty());
  // One image is used in three ways.
  ASSERT_THAT(files, SizeIs(7));
  const auto color = DecodeTexture(files.at("texture/Wood.color"));
  ASSERT_EQ(color.status(), OkStatus());
  EXPECT_EQ(color->format, TextureFormat::kRgba8Srgb);
  EXPECT_EQ(color->width, 2);
  EXPECT_EQ(DecodeTexture(files.at("texture/Wood.data"))->format,
            TextureFormat::kRgba8);
  EXPECT_TRUE(files.contains("texture/Wood.normal"));

  const auto a = DecodeMaterial(types_, files.at("material/A"));
  ASSERT_EQ(a.status(), OkStatus());
  EXPECT_EQ(a->base_color, (Color{0.5f, 0.25f, 1, 0.75f}));
  EXPECT_EQ(a->metallic, 0.5f);
  EXPECT_EQ(a->roughness, 0.25f);
  EXPECT_EQ(a->base_color_texture.texture.id,
            ImportedAssetId(id_, "texture/Wood.color"));
  EXPECT_EQ(a->base_color_texture.wrap_u, TextureWrap::kRepeat);
  EXPECT_EQ(a->metallic_roughness_texture.texture.id,
            ImportedAssetId(id_, "texture/Wood.data"));
  EXPECT_EQ(a->metallic_roughness_texture.uv_set, 1);
  EXPECT_EQ(a->metallic_roughness_texture.wrap_u, TextureWrap::kClamp);
  EXPECT_EQ(a->metallic_roughness_texture.wrap_v, TextureWrap::kMirror);
  EXPECT_EQ(a->metallic_roughness_texture.filter, TextureFilter::kNearest);
  EXPECT_EQ(a->normal_strength, 2);
  EXPECT_EQ(a->normal_texture.offset, Vec2(1, 2));
  EXPECT_EQ(a->normal_texture.rotation, 0.5f);
  EXPECT_EQ(a->normal_texture.scale, Vec2(3, 4));
  EXPECT_EQ(a->occlusion_strength, 0.5f);
  EXPECT_EQ(a->emissive, Vec3(1, 0, 0.5f));
  EXPECT_EQ(a->emissive_strength, 5);
  EXPECT_EQ(a->alpha_mode, AlphaMode::kMask);
  EXPECT_EQ(a->alpha_cutoff, 0.25f);
  EXPECT_TRUE(a->double_sided);
  EXPECT_FALSE(a->unlit);
  const auto b = DecodeMaterial(types_, files.at("material/B"));
  ASSERT_EQ(b.status(), OkStatus());
  EXPECT_EQ(b->alpha_mode, AlphaMode::kBlend);
  EXPECT_EQ(b->metallic, 1);  // The default of glTF, unlike ours.
  EXPECT_TRUE(b->unlit);

  const auto mesh = DecodeMesh(files.at("mesh/Quad"));
  ASSERT_THAT(mesh->submeshes, SizeIs(4));
  EXPECT_EQ(mesh->submeshes[0].material_slot, 0);
  EXPECT_EQ(mesh->submeshes[1].material_slot, 1);
  EXPECT_EQ(mesh->submeshes[2].material_slot, 2);
  EXPECT_EQ(mesh->submeshes[3].material_slot, 1);
  const auto scene = PrefabOf(files);
  EXPECT_THAT(
      scene->TryGet<MeshRenderer>(FindByName(*scene, "Quad"))->materials,
      ElementsAre(AssetRef(),
                  AssetRef{.id = ImportedAssetId(id_, "material/A")},
                  AssetRef{.id = ImportedAssetId(id_, "material/B")}));
}

TEST_F(GltfImporterTest, ImportsNodesAndLights) {
  GltfBuilder builder;
  builder.json["extensionsUsed"] = {"KHR_lights_punctual"};
  builder.json["extensions"]["KHR_lights_punctual"]["lights"] = Json::array(
      {{{"type", "point"}, {"intensity", 4}, {"color", {1, 0.5, 0}}},
       {{"type", "spot"},
        {"range", 7},
        {"spot", {{"innerConeAngle", 0.2}, {"outerConeAngle", 0.3}}}},
       {{"type", "directional"}, {"intensity", 9}}});
  const auto light = [](int index) {
    return Json{{"KHR_lights_punctual", {{"light", index}}}};
  };
  const float half = std::sqrt(0.5f);
  builder.json["nodes"] = Json::array(
      {{{"name", "Parent"},
        {"translation", {1, 2, 3}},
        {"rotation", {0, half, 0, half}},
        {"scale", {2, 2, -2}},
        {"children", {1, 2}}},
       {{"name", "First"}, {"extensions", light(0)}},
       {{"name", "Second"},
        {"matrix", {2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 5, 6, 7, 1}},
        {"extensions", light(1)}},
       {{"extensions", light(2)}},
       {{"name", "Unused"}}});
  builder.json["scenes"][0]["nodes"] = {0, 3};

  const auto scene = PrefabOf(Import(builder.Glb(), {{"scale", 0.5}}));
  EXPECT_EQ(scene->size(), 5);
  const Entity root = scene->Roots()[0];
  EXPECT_EQ(scene->TryGet<Transform>(root)->scale, Vec3(0.5f));
  const Entity parent = FindByName(*scene, "Parent");
  const Transform& transform = *scene->TryGet<Transform>(parent);
  EXPECT_EQ(transform.position, Vec3(1, 2, 3));
  EXPECT_NEAR(transform.rotation.y, half, 1e-6f);
  EXPECT_NEAR(transform.rotation.w, half, 1e-6f);
  EXPECT_EQ(transform.scale, Vec3(2, 2, -2));
  const Entity first = FindByName(*scene, "First");
  const Entity second = FindByName(*scene, "Second");
  EXPECT_THAT(scene->Children(parent), ElementsAre(first, second));
  EXPECT_EQ(scene->TryGet<Transform>(second)->position, Vec3(5, 6, 7));
  EXPECT_EQ(scene->TryGet<Transform>(second)->scale, Vec3(2));

  const auto* const point = scene->TryGet<PointLight>(first);
  ASSERT_NE(point, nullptr);
  EXPECT_EQ(point->color, Vec3(1, 0.5f, 0));
  EXPECT_EQ(point->intensity, 4);
  EXPECT_NEAR(point->range, 20, 1e-3f);  // 4 cd give 0.01 lux there.
  const auto* const spot = scene->TryGet<SpotLight>(second);
  ASSERT_NE(spot, nullptr);
  EXPECT_EQ(spot->range, 7);
  EXPECT_EQ(spot->inner_angle, 0.2f);
  EXPECT_EQ(spot->outer_angle, 0.3f);
  const auto* const sun =
      scene->TryGet<DirectionalLight>(FindByName(*scene, "Node 3"));
  ASSERT_NE(sun, nullptr);
  EXPECT_EQ(sun->intensity, 9);

  const auto dark = PrefabOf(Import(builder.Glb(), {{"lights", false}}));
  EXPECT_EQ(dark->TryGet<PointLight>(FindByName(*dark, "First")), nullptr);
}

TEST_F(GltfImporterTest, ConvertsVertexData) {
  GltfBuilder builder;
  builder.AddQuadMesh();
  auto& attributes = builder.json["meshes"][0]["primitives"][0]["attributes"];
  attributes["COLOR_0"] = builder.AddAccessor<uint8_t>(
      {255, 0, 51, 0, 255, 0, 51, 0, 255, 0, 51, 0, 255, 0, 51, 0}, "VEC3",
      kUint8, 4);
  const size_t color = builder.json["accessors"].size() - 1;
  builder.json["accessors"][color]["normalized"] = true;
  builder.json["bufferViews"].back()["byteStride"] = 4;
  // The second texture coordinates are zero, except for one vertex.
  const size_t indices = builder.AddView(std::string("\x02\x00", 2));
  const size_t values =
      builder.AddView(std::string("\0\0\x80\x3f\0\0\0\x40", 8));
  builder.json["accessors"].push_back(
      {{"componentType", kFloat},
       {"count", 4},
       {"type", "VEC2"},
       {"sparse",
        {{"count", 1},
         {"indices", {{"bufferView", indices}, {"componentType", kUint16}}},
         {"values", {{"bufferView", values}}}}}});
  attributes["TEXCOORD_1"] = builder.json["accessors"].size() - 1;
  const auto mesh = DecodeMesh(Import(builder.Glb()).at("mesh/Quad"));
  ASSERT_EQ(mesh.status(), OkStatus());
  EXPECT_THAT(mesh->vertices[0].color, ElementsAre(65535, 0, 13107, 65535));
  EXPECT_EQ(mesh->vertices[1].uv[1], Vec2(0));
  EXPECT_EQ(mesh->vertices[2].uv[1], Vec2(1, 2));
}

TEST_F(GltfImporterTest, TellsApartEqualAndMissingNames) {
  GltfBuilder builder;
  builder.AddQuadMesh("Same");
  builder.AddQuadMesh("Same");
  builder.AddQuadMesh("");
  builder.AddQuadMesh("Same#1");
  builder.json["scenes"][0]["nodes"] = {0, 1, 2, 3};
  const auto files = Import(builder.Glb());
  EXPECT_THAT(files, SizeIs(5));
  EXPECT_TRUE(files.contains("mesh/Same#0"));
  EXPECT_TRUE(files.contains("mesh/Same#1"));
  EXPECT_TRUE(files.contains("mesh/#2"));
  EXPECT_TRUE(files.contains("mesh/Same#1#"));
}

TEST_F(GltfImporterTest, WarnsAboutWhatIsLeftOut) {
  GltfBuilder builder;
  builder.AddQuadMesh();
  Json lines = builder.QuadPrimitive();
  lines["mode"] = 1;
  builder.json["meshes"][0]["primitives"].push_back(lines);
  builder.json["cameras"] =
      Json::array({{{"type", "perspective"},
                    {"perspective", {{"yfov", 1}, {"znear", 1}}}}});
  const Json sheared = {
      {"matrix", {1, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}}};
  builder.json["nodes"].push_back(sheared);
  builder.json["scenes"][0]["nodes"] = {0, 1};
  Import(builder.Glb());
  EXPECT_THAT(warnings_, Contains(HasSubstr("points and lines")));
  EXPECT_THAT(warnings_, Contains(HasSubstr("cameras")));
  EXPECT_THAT(warnings_, Contains(HasSubstr("shear")));
  EXPECT_THAT(warnings_, SizeIs(3));
}

TEST_F(GltfImporterTest, ExplainsErrors) {
  EXPECT_THAT(ErrorOf(""), HasSubstr("not a valid glTF"));
  EXPECT_THAT(ErrorOf("{}"), HasSubstr("not a valid glTF"));
  EXPECT_THAT(ErrorOf("{}", {{"scale", 0}}), HasSubstr("settings: "));

  GltfBuilder builder;
  builder.AddQuadMesh();
  builder.json["extensionsUsed"] = {"KHR_draco_mesh_compression"};
  EXPECT_EQ(ErrorOf(builder.Glb()), "ok");
  builder.json["extensionsRequired"] = {"KHR_draco_mesh_compression"};
  EXPECT_THAT(ErrorOf(builder.Glb()),
              HasSubstr("needs KHR_draco_mesh_compression"));

  // An accessor of zeros takes no space in the file.
  builder = {};
  builder.AddQuadMesh();
  auto& accessor = builder.json["accessors"][1];
  accessor.erase("bufferView");
  accessor["count"] = 10'000'001;
  EXPECT_THAT(ErrorOf(builder.Glb()), HasSubstr("resource_exhausted"));
  // Nor does using it many times.
  accessor["count"] = 4;
  auto& primitives = builder.json["meshes"][0]["primitives"];
  const Json primitive = primitives[0];
  EXPECT_EQ(ErrorOf(builder.Glb()), "ok");
  builder.json["accessors"].push_back(
      {{"componentType", kUint8}, {"count", 3'999'999}, {"type", "SCALAR"}});
  for (int i = 0; i < 2; ++i) {
    primitives.push_back(primitive);
    primitives.back()["indices"] = builder.json["accessors"].size() - 1;
  }
  EXPECT_EQ(ErrorOf(builder.Glb()), "ok");
  primitives.push_back(primitives.back());
  EXPECT_THAT(ErrorOf(builder.Glb()), HasSubstr("resource_exhausted"));

  builder = {};
  builder.AddQuadMesh();
  builder.json["images"] =
      Json::array({{{"bufferView", 0}, {"mimeType", "image/png"}}});
  builder.json["textures"] = Json::array({{{"source", 0}}});
  builder.json["materials"] =
      Json::array({{{"name", "M"}, {"normalTexture", {{"index", 0}}}}});
  EXPECT_THAT(ErrorOf(builder.Glb()),
              HasSubstr("material \"M\": image \"#0\": not a PNG"));
}

TEST_F(GltfImporterTest, GivesTheSameResultThroughThePipeline) {
  GltfBuilder builder;
  builder.AddQuadMesh();
  ASSERT_EQ(files_.WriteFile("assets/Tank.glb", builder.Glb()), OkStatus());
  AssetPipeline pipeline(files_);
  pipeline.AddImporter(std::make_unique<GltfImporter>());
  const auto report = pipeline.Refresh();
  ASSERT_EQ(report.status(), OkStatus());
  EXPECT_THAT(report->problems, IsEmpty());
  ASSERT_THAT(pipeline.List(), SizeIs(2));
  EXPECT_EQ(pipeline.List()[0]->type, AssetType::kPrefab);
  const AssetId prefab = pipeline.List()[0]->id;
  EXPECT_EQ(pipeline.List()[1]->path, "Tank.glb#mesh/Quad");
  // The reference in the prefab leads to the mesh.
  const auto scene = PrefabOf({{"", *pipeline.Load(prefab)}});
  const AssetId mesh =
      scene->TryGet<MeshRenderer>(FindByName(*scene, "Quad"))->mesh.id;
  ASSERT_NE(pipeline.Find(mesh), nullptr);
  EXPECT_EQ(pipeline.Find(mesh)->type, AssetType::kMesh);
}

// Set MOENGINE_FUZZ_ITERATIONS for a longer search, best with the asan preset.
TEST_F(GltfImporterTest, SurvivesDamagedFiles) {
  const char* const value = std::getenv("MOENGINE_FUZZ_ITERATIONS");
  const int iterations =
      value ? static_cast<int>(std::strtol(value, nullptr, 10)) : 3'000;
  GltfBuilder original;
  original.AddQuadMesh();
  const size_t view = original.AddView(MakePng(2, 2, 3, "abcdefghijkl"));
  original.json["images"] =
      Json::array({{{"bufferView", view}, {"mimeType", "image/png"}}});
  original.json["textures"] = Json::array({{{"source", 0}}});
  original.json["materials"] =
      Json::array({{{"normalTexture", {{"index", 0}, {"texCoord", 0}}}}});
  original.json["meshes"][0]["primitives"][0]["material"] = 0;
  original.json["nodes"].push_back(
      {{"translation", {1, 2, 3}}, {"children", {0}}});
  original.json["scenes"][0]["nodes"] = {1};

  std::mt19937 random(4);
  const auto interesting = [&]() -> Json {
    const std::vector<Json> values = {0,
                                      1,
                                      2,
                                      3,
                                      -1,
                                      255,
                                      65536,
                                      4294967295u,
                                      1e300,
                                      0.5,
                                      "",
                                      "VEC4",
                                      "SCALAR",
                                      true,
                                      nullptr,
                                      Json::array(),
                                      Json::object(),
                                      9007199254740993};
    return values[random() % values.size()];
  };
  const Json settings = Json::object();
  int accepted = 0;
  for (int i = 0; i < iterations; ++i) {
    GltfBuilder damaged = original;
    std::string file;
    if (random() % 4 == 0) {
      file = damaged.Glb();
      for (size_t k = random() % 4 + 1; k > 0; --k) {
        file[random() % file.size()] = static_cast<char>(random() % 256);
      }
      if (random() % 4 == 0) file.resize(random() % file.size());
    } else {
      for (size_t k = random() % 3 + 1; k > 0; --k) {
        const Json flat = damaged.json.flatten();
        auto entry = flat.begin();
        std::advance(entry, static_cast<int>(random() % flat.size()));
        const Json::json_pointer pointer(entry.key());
        if (random() % 5 == 0) {
          damaged.json.at(pointer.parent_pointer()) = interesting();
        } else {
          damaged.json.at(pointer) = interesting();
        }
        if (!damaged.json.is_object() || damaged.json.empty()) break;
      }
      if (damaged.buffer.size() > 4 && random() % 4 == 0) {
        damaged.buffer[random() % damaged.buffer.size()] =
            static_cast<char>(random() % 256);
      }
      if (!damaged.json.is_object()) continue;
      file = damaged.Glb();
    }
    ImportContext context(files_, id_, "assets/a.glb", file, settings);
    const auto result = importer_.Import(context);
    if (!result.ok()) continue;
    ++accepted;
    for (const ImportedAsset& asset : result->assets) {
      if (asset.type == AssetType::kMesh) {
        ASSERT_EQ(DecodeMesh(asset.file).status(), OkStatus()) << i;
      } else if (asset.type == AssetType::kMaterial) {
        ASSERT_EQ(DecodeMaterial(types_, asset.file).status(), OkStatus()) << i;
      }
    }
  }
  // Otherwise this would test little more than the parser.
  EXPECT_GT(accepted, iterations / 20);
}

}  // namespace
}  // namespace moengine
