#include "moengine/editor/project.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <memory>

#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/runtime/game.h"
#include "moengine/scene/component_registry.h"
#include "moengine/scene/scene.h"
#include "moengine/scene/scene_file.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::HasSubstr;
using testing::SizeIs;

class ProjectTest : public testing::Test {
 protected:
  ProjectTest() {
    RegisterEngineComponents(components_);
    logger_.AddSink(log_);
  }

  TempDir directory_;
  ComponentRegistry components_;
  Logger logger_;
  std::shared_ptr<MemoryLogSink> log_ = std::make_shared<MemoryLogSink>(100);
};

TEST_F(ProjectTest, NeedsSettings) {
  EXPECT_EQ(
      Project::Open(directory_.path(), components_, logger_).status().code(),
      StatusCode::kNotFound);
  WriteRaw(directory_.path() / "project.json", "{}");
  EXPECT_THAT(
      Project::Open(directory_.path(), components_, logger_).status().message(),
      HasSubstr("project.json: "));
}

TEST_F(ProjectTest, ImportsAndReadsPrefabs) {
  WriteRaw(directory_.path() / "project.json",
           R"({"format": "moengine.project", "name": "Tetris"})");
  std::filesystem::create_directories(directory_.path() / "assets");
  Scene scene(components_);
  scene.Create("block");
  WriteRaw(directory_.path() / "assets" / "block.prefab.json",
           *WritePrefab(scene));
  WriteRaw(directory_.path() / "assets" / "bad.prefab.json", "{");

  const auto project = Project::Open(directory_.path(), components_, logger_);
  ASSERT_EQ(project.status(), OkStatus());
  EXPECT_EQ((*project)->settings().name, "Tetris");
  ASSERT_EQ((*project)->RefreshAssets().status(), OkStatus());
  ASSERT_THAT(log_->Entries(), SizeIs(1));
  EXPECT_THAT(log_->Entries()[0].message, HasSubstr("parse error"));
  // The same problem is not logged again.
  const auto again = (*project)->RefreshAssets();
  ASSERT_EQ(again.status(), OkStatus());
  EXPECT_THAT(again->problems, SizeIs(1));
  EXPECT_THAT(log_->Entries(), SizeIs(1));
  ASSERT_THAT((*project)->assets().List(), SizeIs(1));
  const AssetInfo& asset = *(*project)->assets().List()[0];
  const auto text =
      (*project)->ReadPrefab({.id = asset.id, .path = asset.path});
  ASSERT_EQ(text.status(), OkStatus());
  EXPECT_THAT(*text, HasSubstr("block"));
  EXPECT_EQ((*project)
                ->ReadPrefab({.id = AssetId::Random(), .path = ""})
                .status()
                .code(),
            StatusCode::kNotFound);
}

}  // namespace
}  // namespace moengine
