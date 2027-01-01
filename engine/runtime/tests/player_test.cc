#include "moengine/runtime/player.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "cube_file.h"
#include "moengine/assets/original_file.h"
#include "moengine/renderer/components.h"
#include "moengine/runtime/game.h"
#include "moengine/scene/components.h"
#include "moengine/scene/scene_file.h"
#include "moengine/script/script_component.h"
#include "temp_dir.h"
#include "test_gpu.h"

namespace moengine {
namespace {

using testing::HasSubstr;

class PlayerTest : public testing::Test {
 protected:
  PlayerTest() {
    logger_.AddSink(log_);
    RegisterEngineComponents(components_);
    scene_ = std::make_unique<Scene>(components_);
    camera_ = scene_->Create("camera");
    scene_->Set(camera_, Transform{.position = Vec3(0, 0, 5)});
    scene_->Set(camera_, Camera{});
  }

  // Writes the scene and plays it as a test.
  Status PlayTest() {
    // Keeps the driver loaded, see test_gpu.cc. Without a GPU, TestGame fails.
    (void)CreateTestDevice({});
    const auto path = directory_.path() / kGamePackageName;
    const auto writer = GamePackageWriter::Create(path);
    MO_RETURN_IF_ERROR(writer.status());
    MO_ASSIGN_OR_RETURN(const std::string scene, WriteScene(*scene_));
    MO_RETURN_IF_ERROR((*writer)->AddScene("main.scene.json", scene));
    for (const auto& [asset, file] : assets_) {
      MO_RETURN_IF_ERROR((*writer)->AddAsset(asset, *PackContent(file)));
    }
    ProjectSettings settings;
    settings.start_scene = "main.scene.json";
    MO_RETURN_IF_ERROR((*writer)->Finish(settings));
    MO_ASSIGN_OR_RETURN(const std::unique_ptr<GamePackage> package,
                        GamePackage::Open(path));
    return TestGame({.package = package.get(),
                     .logger = &logger_,
                     .user_directory = user_.path(),
                     .vulkan_library = TestVulkanLibrary(),
                     .frame_limit = 120});
  }

  AssetRef AddAsset(const std::string& path, const std::string& file) {
    const AssetRef asset{.id = AssetId::Random(), .path = path};
    assets_.emplace_back(asset, file);
    return asset;
  }
  void AddScript(const std::string& body) {
    const AssetRef script = AddAsset(
        "test.lua", EncodeOriginalFile(AssetType::kScript,
                                       "local S = {}\n" + body + "\nreturn S"));
    scene_->Set(camera_, Script{.scripts = {{.script = script}}});
  }

  Logger logger_;
  const std::shared_ptr<MemoryLogSink> log_ =
      std::make_shared<MemoryLogSink>(100);
  ComponentRegistry components_;
  std::unique_ptr<Scene> scene_;
  Entity camera_ = kNullEntity;
  std::vector<std::pair<AssetRef, std::string>> assets_;
  const TempDir directory_;
  const TempDir user_;
};

TEST_F(PlayerTest, PlaysThePackage) {
  AddScript(R"(
    function S:on_start() self.frames = 0 end
    function S:on_update()
      self.frames = self.frames + 1
      if self.frames == 120 then Save.set("frames", 120) end
    end)");
  const AssetRef cube = AddAsset("cube.glb#mesh/Cube", CubeFile(1));
  scene_->Set(scene_->Create("cube"), MeshRenderer{.mesh = cube});
  EXPECT_EQ(PlayTest(), OkStatus());
  EXPECT_THAT(ReadRaw(user_.path() / "save.json"), HasSubstr("120"));
}

TEST_F(PlayerTest, ReportsErrorsInScripts) {
  AddScript(R"(function S:on_update() error("it broke") end)");
  EXPECT_THAT(PlayTest().message(), HasSubstr("it broke"));
}

TEST_F(PlayerTest, ReportsWhatCannotBeDrawn) {
  const StatusOr<std::unique_ptr<Renderer>> renderer =
      CreateTestRenderer({.logger = &logger_, .load_asset = [](const AssetId&) {
                            return StatusOr<std::string>("");
                          }});
  MO_SKIP_WITHOUT_GPU(renderer.status());
  scene_->Set(scene_->Create("cube"),
              MeshRenderer{.mesh = {.id = AssetId::Random(), .path = "gone"}});
  EXPECT_FALSE(PlayTest().ok());
}

TEST_F(PlayerTest, ReportsAMissingStartScene) {
  const auto path = directory_.path() / kGamePackageName;
  const auto writer = GamePackageWriter::Create(path);
  ASSERT_EQ(writer.status(), OkStatus());
  ASSERT_EQ((*writer)->Finish({.start_scene = "gone.scene.json"}), OkStatus());
  const auto package = GamePackage::Open(path);
  ASSERT_EQ(package.status(), OkStatus());
  const Status status = TestGame(
      {.package = package->get(), .logger = &logger_, .frame_limit = 1});
  EXPECT_EQ(status.code(), StatusCode::kNotFound);
  EXPECT_THAT(status.message(), HasSubstr("gone.scene.json"));
}

}  // namespace
}  // namespace moengine
