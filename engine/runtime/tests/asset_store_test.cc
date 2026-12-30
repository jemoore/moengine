#include "moengine/runtime/asset_store.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <atomic>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "moengine/assets/material.h"
#include "moengine/assets/original_file.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

class AssetStoreTest : public testing::TestWithParam<int> {
 protected:
  AssetStoreTest() { logger_.AddSink(log_); }

  AssetRef Add(const std::string& path, std::string file = "x") {
    const AssetRef asset{.id = AssetId::Random(), .path = path};
    files_[asset.id] = std::move(file);
    assets_.push_back(asset);
    store_.SetAssets(assets_);
    return asset;
  }

  Logger logger_;
  const std::shared_ptr<MemoryLogSink> log_ =
      std::make_shared<MemoryLogSink>(100);
  std::map<AssetId, std::string> files_;
  std::vector<AssetRef> assets_;
  std::atomic<int> loads_ = 0;
  JobSystem jobs_{GetParam()};
  AssetStore store_{logger_, &jobs_,
                    [this](const AssetId& id) -> StatusOr<std::string> {
                      ++loads_;
                      const auto it = files_.find(id);
                      if (it != files_.end()) return it->second;
                      return Status(StatusCode::kNotFound, "it is gone");
                    }};
};

INSTANTIATE_TEST_SUITE_P(WorkerCounts, AssetStoreTest,
                         testing::Values(0, 1, 4));

TEST_P(AssetStoreTest, FindsPaths) {
  const AssetRef explosion = Add("prefabs/explosion.prefab.json");
  const AssetRef crate = Add("crate.glb");
  const AssetRef mesh = Add("crate.glb#mesh/Crate.001");
  const AssetRef image = Add("a.b/logo.png");
  Add("a.b/logo.ogg");
  EXPECT_EQ(*store_.Find("prefabs/explosion"), explosion);
  EXPECT_EQ(*store_.Find("prefabs/explosion.prefab.json"), explosion);
  EXPECT_EQ(*store_.Find("crate"), crate);
  EXPECT_EQ(*store_.Find("crate.glb#mesh/Crate.001"), mesh);
  EXPECT_EQ(*store_.Find("a.b/logo.png"), image);
  EXPECT_THAT(store_.Find("a.b/logo").status().message(),
              HasSubstr("can be \"a.b/logo.png\" or \"a.b/logo.ogg\""));
  const Status missing = store_.Find("prefabs/explosoin").status();
  EXPECT_EQ(missing.code(), StatusCode::kNotFound);
  EXPECT_THAT(missing.message(), HasSubstr("mean \"prefabs/explosion\""));
  EXPECT_FALSE(store_.Find("").ok());
  EXPECT_EQ(store_.PathOf(crate.id), "crate.glb");
  const AssetId unknown = AssetId::Random();
  EXPECT_EQ(store_.PathOf(unknown), unknown.ToString());
}

TEST_P(AssetStoreTest, PreloadsWithReferences) {
  TypeRegistry types;
  RegisterMaterialTypes(types);
  const AssetRef texture = Add("texture.png", "pixels");
  Material material;
  material.base_color_texture.texture = texture;
  const AssetRef gold =
      Add("gold.material.json", *EncodeMaterial(types, material));
  // Also refers to itself, and to something that is gone.
  const AssetId self = AssetId::Random();
  const AssetId gone = AssetId::Random();
  files_[self] = EncodeOriginalFile(
      AssetType::kPrefab, R"([{"id": ")" + gold.id.ToString() +
                              R"(", "path": "a"}, {"id": ")" + self.ToString() +
                              R"(", "path": "b"}, {"id": ")" + gone.ToString() +
                              R"(", "path": "gone.png"}])");
  std::vector<int> done;
  store_.Preload({{.id = self}}, [&] {
    done.push_back(1);
    store_.Preload({}, [&] { done.push_back(3); });
  });
  store_.Preload({texture}, [&] { done.push_back(2); });
  EXPECT_THAT(done, IsEmpty());
  store_.Update(/*wait=*/true);
  EXPECT_THAT(done, ElementsAre(1, 2));
  store_.Update(/*wait=*/true);
  EXPECT_THAT(done, ElementsAre(1, 2, 3));
  EXPECT_EQ(loads_, 4);
  ASSERT_THAT(log_->Entries(), SizeIs(1));
  EXPECT_THAT(log_->Entries()[0].message, HasSubstr("gone"));

  EXPECT_EQ(*store_.Load(texture.id), "pixels");
  EXPECT_EQ(*store_.Load(gold.id), files_[gold.id]);
  EXPECT_EQ(loads_, 4);
  EXPECT_EQ(store_.Load(gone).status().code(), StatusCode::kNotFound);

  // They stay for the next scene, and end with it.
  store_.SceneChanged();
  EXPECT_EQ(*store_.Load(texture.id), "pixels");
  EXPECT_EQ(loads_, 5);  // Only for the one that is gone.
  store_.SceneChanged();
  EXPECT_EQ(*store_.Load(texture.id), "pixels");
  EXPECT_EQ(loads_, 6);
}

TEST_P(AssetStoreTest, PathsOfReferencesAreOptional) {
  const AssetRef texture = Add("texture.png", "pixels");
  const AssetId prefab = AssetId::Random();
  files_[prefab] = EncodeOriginalFile(
      AssetType::kPrefab,
      R"({"entities": [{"id": "6f1c0f0e-5f0a-4b43-9d3b-0b9a3f2d7c11",
          "name": "a", "t": {"id": ")" +
          texture.id.ToString() + R"("}}]})");
  store_.Preload({{.id = prefab}}, [] {});
  store_.Update(/*wait=*/true);
  EXPECT_EQ(loads_, 2);  // Not the entity, which also has an ID.
  EXPECT_THAT(log_->Entries(), IsEmpty());
}

TEST_P(AssetStoreTest, DoesNotCallBackIntoAnotherScene) {
  const AssetRef asset = Add("a.png");
  int done = 0;
  store_.Preload({asset}, [&] { ++done; });
  store_.SceneChanged();
  store_.Update(/*wait=*/true);
  EXPECT_EQ(done, 0);
}

TEST_P(AssetStoreTest, ChangedFilesCanBeDropped) {
  const AssetRef asset = Add("a.png", "old");
  store_.Preload({asset}, [] {});
  store_.Update(/*wait=*/true);
  files_[asset.id] = "new";
  EXPECT_EQ(*store_.Load(asset.id), "old");
  store_.Drop(asset.id);
  EXPECT_EQ(*store_.Load(asset.id), "new");
}

TEST_P(AssetStoreTest, DoesNotKeepWhatChangedWhileItWasRead) {
  const AssetRef asset{.id = AssetId::Random(), .path = "a.png"};
  std::atomic<int> reads = 0;
  AssetStore* changing = nullptr;
  AssetStore store(logger_, &jobs_,
                   [&](const AssetId& id) -> StatusOr<std::string> {
                     if (++reads > 1) return std::string("new");
                     changing->Drop(id);  // As if the file changed just now.
                     return std::string("old");
                   });
  changing = &store;
  store.Preload({asset}, [] {});
  store.Update(/*wait=*/true);
  EXPECT_EQ(*store.Load(asset.id), "new");
}

}  // namespace
}  // namespace moengine
