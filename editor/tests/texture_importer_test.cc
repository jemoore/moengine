#include "moengine/editor/texture_importer.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "image_files.h"
#include "moengine/assets/texture.h"
#include "moengine/editor/asset_pipeline.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

class TextureImporterTest : public testing::Test {
 protected:
  TextureImporterTest() {
    pipeline_.AddImporter(std::make_unique<TextureImporter>());
  }

  Status Import(const std::string& source, const Json& settings) {
    ImportContext context(files_, AssetId::Random(), "assets/a.png", source,
                          settings);
    return TextureImporter().Import(context).status();
  }

  TempDir dir_;
  FileSystem files_ = *FileSystem::Open(dir_.path());
  AssetPipeline pipeline_{files_};
};

TEST_F(TextureImporterTest, ImportsThroughThePipeline) {
  const std::string pixels(size_t{8} * 4 * 3, 'x');
  ASSERT_EQ(files_.WriteFile("assets/a.png", MakePng(8, 4, 3, pixels)),
            OkStatus());
  ASSERT_EQ(files_.WriteFile("assets/b.JPG", MakeJpeg(8, 4, 3, pixels)),
            OkStatus());
  const auto report = pipeline_.Refresh();
  ASSERT_EQ(report.status(), OkStatus());
  EXPECT_THAT(report->problems, IsEmpty());
  ASSERT_THAT(pipeline_.List(), SizeIs(2));
  for (const AssetInfo* asset : pipeline_.List()) {
    EXPECT_EQ(asset->type, AssetType::kTexture);
    const auto file = pipeline_.Load(asset->id);
    ASSERT_EQ(file.status(), OkStatus());
    const auto texture = DecodeTexture(*file);
    ASSERT_EQ(texture.status(), OkStatus());
    EXPECT_EQ(texture->format, TextureFormat::kRgba8Srgb);
    EXPECT_EQ(texture->width, 8);
    EXPECT_THAT(texture->mips, SizeIs(4));
  }
}

TEST_F(TextureImporterTest, ChecksSettings) {
  const std::string image = MakePng(1, 1, 3, "abc");
  EXPECT_EQ(Import(image, Json::object()), OkStatus());
  EXPECT_EQ(Import(image, {{"usage", "normal"}, {"max_size", 16}}), OkStatus());
  EXPECT_THAT(Import(image, {{"max_size", 0}}).ToString(),
              HasSubstr("settings: "));
  EXPECT_THAT(Import(image, {{"usage", "colour"}}).ToString(),
              HasSubstr("did you mean \"color\"?"));
  EXPECT_THAT(Import(image, {{"mipmap", true}}).ToString(),
              HasSubstr("mipmaps"));
}

TEST_F(TextureImporterTest, ReportsDamagedImages) {
  EXPECT_EQ(Import("nonsense", Json::object()).code(),
            StatusCode::kInvalidArgument);
}

}  // namespace
}  // namespace moengine
