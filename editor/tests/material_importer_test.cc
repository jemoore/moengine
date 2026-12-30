#include "moengine/editor/material_importer.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "moengine/assets/material.h"
#include "moengine/core/file_system.h"
#include "moengine/editor/asset_pipeline.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

class MaterialImporterTest : public testing::Test {
 protected:
  Status Import(const std::string& source,
                const Json& settings = Json::object()) {
    ImportContext context(files_, AssetId::Random(), "assets/a.material.json",
                          source, settings);
    return MaterialImporter().Import(context).status();
  }

  TempDir dir_;
  FileSystem files_ = *FileSystem::Open(dir_.path());
};

TEST_F(MaterialImporterTest, ImportsThroughThePipeline) {
  AssetPipeline pipeline(files_);
  pipeline.AddImporter(std::make_unique<MaterialImporter>());
  ASSERT_EQ(files_.WriteFile("assets/Gold.Material.json",
                             R"({"metallic": 1, "roughness": 0.25})"),
            OkStatus());
  // Other JSON files are not materials.
  ASSERT_EQ(files_.WriteFile("assets/other.json", "{}"), OkStatus());
  const auto report = pipeline.Refresh();
  ASSERT_EQ(report.status(), OkStatus());
  EXPECT_THAT(report->problems, IsEmpty());
  ASSERT_THAT(pipeline.List(), SizeIs(1));
  const AssetInfo& asset = *pipeline.List()[0];
  EXPECT_EQ(asset.type, AssetType::kMaterial);
  TypeRegistry types;
  RegisterMaterialTypes(types);
  const auto material = DecodeMaterial(types, *pipeline.Load(asset.id));
  ASSERT_EQ(material.status(), OkStatus());
  EXPECT_EQ(material->metallic, 1);
  EXPECT_EQ(material->roughness, 0.25f);
  EXPECT_EQ(material->base_color.r, 1);
}

TEST_F(MaterialImporterTest, ReportsMistakes) {
  EXPECT_EQ(Import("{}"), OkStatus());
  EXPECT_FALSE(Import("{").ok());
  EXPECT_FALSE(Import("[1]").ok());
  EXPECT_THAT(Import(R"({"metalic": 1})").message(), HasSubstr("metallic"));
  EXPECT_THAT(Import(R"({"roughness": 2})").message(), HasSubstr("roughness"));
  EXPECT_THAT(Import("{}", {{"a", 1}}).message(), HasSubstr("settings"));
}

}  // namespace
}  // namespace moengine
