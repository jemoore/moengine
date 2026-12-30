#include "moengine/editor/original_importers.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "moengine/assets/original_file.h"
#include "moengine/core/file_system.h"
#include "moengine/editor/asset_pipeline.h"
#include "moengine/scene/component_registry.h"
#include "moengine/scene/prefab.h"
#include "moengine/scene/scene.h"
#include "moengine/scene/scene_file.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

std::string ReadFrom(const std::string& directory, const std::string& name) {
  const auto files = FileSystem::Open(directory);
  EXPECT_EQ(files.status(), OkStatus());
  return files->ReadFile(name).value();
}

class OriginalImportersTest : public testing::Test {
 protected:
  Status Import(const Importer& importer, const std::string& source,
                const Json& settings = Json::object()) {
    ImportContext context(files_, AssetId::Random(), "assets/file", source,
                          settings);
    return importer.Import(context).status();
  }

  const std::string sound_ = ReadFrom(MOENGINE_CLIPS_DIRECTORY, "tone.ogg");
  const std::string font_ =
      ReadFrom(MOENGINE_FONTS_DIRECTORY, "Roboto-Regular.ttf");
  const std::string script_ = "local a = {}\nreturn a\n";
  TempDir dir_;
  FileSystem files_ = *FileSystem::Open(dir_.path());
};

TEST_F(OriginalImportersTest, StoreTheSource) {
  AssetPipeline pipeline(files_);
  pipeline.AddImporter(std::make_unique<ScriptImporter>());
  pipeline.AddImporter(std::make_unique<AudioImporter>());
  pipeline.AddImporter(std::make_unique<FontImporter>());
  ASSERT_EQ(files_.WriteFile("assets/a.lua", script_), OkStatus());
  ASSERT_EQ(files_.WriteFile("assets/b.OGG", sound_), OkStatus());
  ASSERT_EQ(files_.WriteFile("assets/c.ttf", font_), OkStatus());
  const auto report = pipeline.Refresh();
  ASSERT_EQ(report.status(), OkStatus());
  EXPECT_THAT(report->problems, IsEmpty());
  ASSERT_THAT(pipeline.List(), SizeIs(3));
  for (const AssetInfo* asset : pipeline.List()) {
    const auto file = pipeline.Load(asset->id);
    ASSERT_EQ(file.status(), OkStatus());
    const auto source = DecodeOriginalFile(*file, asset->type);
    ASSERT_EQ(source.status(), OkStatus());
    EXPECT_TRUE(*source == (asset->type == AssetType::kScript  ? script_
                            : asset->type == AssetType::kAudio ? sound_
                                                               : font_));
  }
}

TEST_F(OriginalImportersTest, ReportMistakes) {
  // It names the file and the line, and does not run the script.
  EXPECT_THAT(Import(ScriptImporter(), "local a = 1\nlocal = 2\n").message(),
              HasSubstr("assets/file:2:"));
  EXPECT_EQ(Import(ScriptImporter(), "error('must not run')"), OkStatus());
  EXPECT_FALSE(Import(ScriptImporter(), "\x1bLua").ok());  // Compiled.
  EXPECT_FALSE(
      Import(AudioImporter(), sound_.substr(0, sound_.size() / 2)).ok());
  EXPECT_FALSE(Import(FontImporter(), font_.substr(0, font_.size() / 2)).ok());
  const Json settings = {{"volume", 1}};
  EXPECT_THAT(Import(ScriptImporter(), script_, settings).message(),
              HasSubstr("settings"));
  EXPECT_THAT(Import(AudioImporter(), sound_, settings).message(),
              HasSubstr("settings"));
  EXPECT_THAT(Import(FontImporter(), font_, settings).message(),
              HasSubstr("settings"));
}

TEST_F(OriginalImportersTest, ImportsPrefabs) {
  const ComponentRegistry components;
  const PrefabImporter importer(components);
  Scene scene(components);
  scene.Create("tree");
  const std::string prefab = WritePrefab(scene).value();
  const Json settings = Json::object();
  ImportContext context(files_, AssetId::Random(), "tree.prefab.json", prefab,
                        settings);
  const auto result = importer.Import(context);
  ASSERT_EQ(result.status(), OkStatus());
  ASSERT_THAT(result->assets, SizeIs(1));
  EXPECT_EQ(result->assets[0].type, AssetType::kPrefab);
  EXPECT_EQ(*DecodeOriginalFile(result->assets[0].file, AssetType::kPrefab),
            prefab);

  EXPECT_FALSE(Import(importer, "{").ok());
  scene.Create("second root");
  EXPECT_FALSE(Import(importer, WriteScene(scene).value()).ok());
  EXPECT_THAT(Import(importer, prefab, {{"scale", 1}}).message(),
              HasSubstr("settings"));
}

}  // namespace
}  // namespace moengine
