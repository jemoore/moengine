#include "moengine/runtime/game_package.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <functional>
#include <string>

#include "temp_dir.h"

namespace moengine {
namespace {

using testing::HasSubstr;
using testing::StartsWith;

class GamePackageTest : public testing::Test {
 protected:
  // A package with files that `add` adds, which need not be a game.
  Status OpenAfter(const std::function<void(PackageWriter&)>& add) {
    const auto writer = PackageWriter::Create(path_);
    EXPECT_EQ(writer.status(), OkStatus());
    add(**writer);
    EXPECT_EQ((*writer)->Finish(), OkStatus());
    return GamePackage::Open(path_).status();
  }

  const TempDir directory_;
  const std::filesystem::path path_ = directory_.path() / kGamePackageName;
};

constexpr const char* kSettings =
    R"({"format": "moengine.project", "name": "x"})";

TEST_F(GamePackageTest, ReturnsWhatWasWritten) {
  const AssetRef asset{.id = AssetId::Random(), .path = "scripts/a.lua"};
  {
    const auto writer = GamePackageWriter::Create(path_);
    ASSERT_EQ(writer.status(), OkStatus());
    EXPECT_EQ((*writer)->AddScene("scenes/main.scene.json", "scene"),
              OkStatus());
    EXPECT_EQ((*writer)->AddAsset(asset, *PackContent("cooked")), OkStatus());
    ProjectSettings settings;
    settings.name = "Tetris";
    settings.start_scene = "scenes/main.scene.json";
    EXPECT_EQ((*writer)->Finish(settings), OkStatus());
  }
  const auto package = GamePackage::Open(path_);
  ASSERT_EQ(package.status(), OkStatus());
  EXPECT_EQ((*package)->settings().name, "Tetris");
  EXPECT_EQ((*package)->settings().start_scene, "scenes/main.scene.json");
  ASSERT_EQ((*package)->assets().size(), 1);
  EXPECT_EQ((*package)->assets()[0].id, asset.id);
  EXPECT_EQ((*package)->assets()[0].path, "scripts/a.lua");
  EXPECT_EQ(*(*package)->ReadScene("scenes/main.scene.json"), "scene");
  EXPECT_EQ(*(*package)->ReadAsset(asset.id), "cooked");

  EXPECT_EQ((*package)->ReadScene("project.json").status().code(),
            StatusCode::kNotFound);
  const Status missing = (*package)->ReadScene("scenes/b").status();
  EXPECT_EQ(missing.code(), StatusCode::kNotFound);
  EXPECT_EQ(missing.message(), "the game has no such scene");
  EXPECT_EQ((*package)->ReadAsset(AssetId::Random()).status().code(),
            StatusCode::kNotFound);
}

TEST_F(GamePackageTest, RefusesAPackageThatIsNoGame) {
  EXPECT_EQ(OpenAfter([](PackageWriter&) {}).code(), StatusCode::kNotFound);
  EXPECT_EQ(OpenAfter([](PackageWriter& writer) {
              EXPECT_EQ(writer.Add("project.json", kSettings), OkStatus());
            }).code(),
            StatusCode::kNotFound);
  for (const char* const settings : {"{", R"({"format": "other"})"}) {
    EXPECT_THAT(OpenAfter([&](PackageWriter& writer) {
                  EXPECT_EQ(writer.Add("project.json", settings), OkStatus());
                }).message(),
                StartsWith("project.json: "));
  }
  for (const char* const list : {"[", "{}", "[1]", R"([{"id": "x"}])"}) {
    EXPECT_THAT(OpenAfter([&](PackageWriter& writer) {
                  EXPECT_EQ(writer.Add("project.json", kSettings), OkStatus());
                  EXPECT_EQ(writer.Add("assets.json", list), OkStatus());
                }).message(),
                StartsWith("assets.json: "))
        << list;
  }
}

TEST_F(GamePackageTest, RefusesTheSameAssetTwice) {
  const auto writer = GamePackageWriter::Create(path_);
  ASSERT_EQ(writer.status(), OkStatus());
  const AssetRef asset{.id = AssetId::Random(), .path = "a.png"};
  EXPECT_EQ((*writer)->AddAsset(asset, *PackContent("x")), OkStatus());
  EXPECT_THAT((*writer)->AddAsset(asset, *PackContent("x")).message(),
              HasSubstr("a.png"));
}

}  // namespace
}  // namespace moengine
