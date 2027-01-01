#include "game_files.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "lua_strings.h"
#include "moengine/assets/cooked_file.h"
#include "moengine/core/json.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::IsEmpty;
using testing::UnorderedElementsAre;

TEST(LuaStringsTest, FindsEveryKind) {
  // MSVC has problems with this inside of a macro.
  constexpr std::string_view kScript = R"lua(
    local a = "double" .. 'single'
    b = [[long
text]] c = [==[with ]] inside]==]
    -- "comment"
    --[[ "long
    comment" ]] d = "after"
    --[==[ "x" ]] ]==] e = t[1] t["key"] = "a\"b\\c\n"
    f = a[b[1]] - 2
  )lua";
  EXPECT_THAT(LuaStrings(kScript),
              ElementsAre("double", "single", "long\ntext", "with ]] inside",
                          "after", "key", "a\"b\\c\\n"));
}

TEST(LuaStringsTest, SurvivesDamage) {
  EXPECT_THAT(LuaStrings(""), IsEmpty());
  EXPECT_THAT(LuaStrings("\"open"), ElementsAre("open"));
  EXPECT_THAT(LuaStrings("\"open\\"), ElementsAre("open\\"));
  EXPECT_THAT(LuaStrings("[[open"), ElementsAre("open"));
  EXPECT_THAT(LuaStrings("--[[open"), IsEmpty());
  EXPECT_THAT(LuaStrings("--"), IsEmpty());
  EXPECT_THAT(LuaStrings("[=="), IsEmpty());
}

class GameFilesTest : public testing::Test {
 protected:
  GameFilesTest() {
    settings_.start_scene = "scenes/main.scene.json";
    AddScene("scenes/main.scene.json", "[]");
  }

  void AddScene(const std::string& path, const std::string& text) {
    if (!scenes_.contains(path)) files_.scenes.push_back(path);
    scenes_[path] = text;
  }
  AssetId AddAsset(const std::string& path, AssetType type,
                   const std::string& content = "") {
    const AssetId id = AssetId::Random();
    files_.assets.push_back({.id = id, .type = type, .path = path});
    assets_[id] = EncodeCookedFile(type, 1, content);
    return id;
  }
  AssetId AddImage(const std::string& path) {
    return AddAsset(path, AssetType::kTexture);
  }
  // The start scene refers to it.
  void UseScript(const std::string& text) {
    const AssetId id = AddAsset("scripts/main.lua", AssetType::kScript, text);
    AddScene("scenes/main.scene.json", Reference(id));
  }
  static std::string Reference(const AssetId& id) {
    return Json{{"x", {{"id", id.ToString()}, {"path", "old/name"}}}}.dump();
  }

  GameFiles Collect() {
    files_.read_scene = [this](const std::string& path) {
      return StatusOr<std::string>(scenes_.at(path));
    };
    files_.load_asset = [this](const AssetId& id) {
      return StatusOr<std::string>(assets_.at(id));
    };
    auto result = CollectGameFiles(files_, settings_);
    EXPECT_EQ(result.status(), OkStatus());
    return result.ok() ? *std::move(result) : GameFiles();
  }
  // Without the main script.
  std::vector<std::string> Assets() {
    std::vector<std::string> paths;
    for (const AssetRef& asset : Collect().assets) {
      if (asset.path != "scripts/main.lua") paths.push_back(asset.path);
    }
    return paths;
  }

  ProjectFiles files_;
  ProjectSettings settings_;
  std::map<std::string, std::string> scenes_;
  std::map<AssetId, std::string> assets_;
};

TEST_F(GameFilesTest, FollowsReferences) {
  const AssetId image = AddImage("a.png");
  const AssetId material =
      AddAsset("m.material.json", AssetType::kMaterial, Reference(image));
  const AssetId prefab =
      AddAsset("p.prefab.json", AssetType::kPrefab, Reference(material));
  AddScene("scenes/main.scene.json", Reference(prefab));
  // Where a reference was made does not matter.
  AddImage("old/name");
  AddScene("scenes/other.scene.json", "[]");
  const GameFiles files = Collect();
  ASSERT_EQ(files.assets.size(), 3);
  EXPECT_EQ(files.assets[0].id, image);
  EXPECT_EQ(files.assets[0].path, "a.png");
  EXPECT_EQ(files.scenes.size(), 1);
  EXPECT_EQ(files.scenes.at("scenes/main.scene.json"), Reference(prefab));
  EXPECT_THAT(files.left_out,
              ElementsAre("old/name", "scenes/other.scene.json"));
}

TEST_F(GameFilesTest, SurvivesCycles) {
  const AssetId a = AddAsset("a.lua", AssetType::kScript, "require('b')");
  AddAsset("b.lua", AssetType::kScript, "require('a')");
  AddScene("scenes/main.scene.json", Reference(a));
  EXPECT_THAT(Assets(), ElementsAre("a.lua", "b.lua"));
}

TEST_F(GameFilesTest, FindsPathsInScripts) {
  AddImage("images/full.png");
  AddImage("images/short.png");
  AddImage("images/comment.png");
  AddAsset("scripts/module.lua", AssetType::kScript);
  AddAsset("crate.glb", AssetType::kPrefab, "{}");
  AddAsset("crate.glb#mesh/Crate", AssetType::kMesh);
  AddAsset("crate.glb#mesh/Lid", AssetType::kMesh);
  AddScene("scenes/two.scene.json", "[1]");
  AddScene("scenes/three.scene.json", "[2]");
  UseScript(R"(
    Assets.find("images/full.png") Assets.find("images/short")
    -- "images/comment"
    require("scripts.module") spawn("crate")
    find("crate.glb#mesh/Lid")
    Scene.load("scenes/two") Scene.load("scenes/three.scene.json"))");
  EXPECT_THAT(Assets(),
              ElementsAre("crate.glb", "crate.glb#mesh/Lid", "images/full.png",
                          "images/short.png", "scripts/module.lua"));
  EXPECT_EQ(Collect().scenes.size(), 3);
}

TEST_F(GameFilesTest, FindsPathsThatScriptsMakeUp) {
  for (const char* const name : {"step1", "step2", "jump"}) {
    AddAsset("audio/" + std::string(name) + ".wav", AssetType::kAudio);
  }
  AddImage("faces/1.png");
  AddImage("step.png");
  AddScene("scenes/level1.scene.json", "[]");
  UseScript(R"(
    play("audio/step" .. n) show(string.format("faces/%d.png", n))
    load("scenes/level" .. n) print("st"))");
  EXPECT_THAT(Assets(),
              ElementsAre("audio/step1.wav", "audio/step2.wav", "faces/1.png"));
  EXPECT_THAT(Collect().left_out, ElementsAre("audio/jump.wav", "step.png"));
  EXPECT_EQ(Collect().scenes.size(), 2);
}

// A whole path is not the beginning of others.
TEST_F(GameFilesTest, PrefersWholePaths) {
  AddImage("images/a.png");
  AddImage("images/ab.png");
  UseScript("find('images/a')");
  EXPECT_THAT(Assets(), ElementsAre("images/a.png"));
}

TEST_F(GameFilesTest, FindsPathsInPropertiesOfScripts) {
  AddImage("images/a.png");
  AddScene("scenes/main.scene.json", R"({"properties": {"x": "images/a"}})");
  EXPECT_THAT(Assets(), ElementsAre("images/a.png"));
}

TEST_F(GameFilesTest, IncludesWhatTheSettingsSay) {
  const AssetId image = AddImage("other/a.png");
  AddAsset("audio/a.wav", AssetType::kAudio);
  AddAsset("audio/more/b.wav", AssetType::kAudio);
  AddAsset("audio2/c.wav", AssetType::kAudio);
  AddAsset("one.prefab.json", AssetType::kPrefab, Reference(image));
  AddScene("scenes/a.scene.json", "[]");
  settings_.exporting.always_include = {"audio/", "one.prefab.json",
                                        "scenes/a.scene.json", "gone"};
  EXPECT_THAT(Assets(), ElementsAre("audio/a.wav", "audio/more/b.wav",
                                    "one.prefab.json", "other/a.png"));
  EXPECT_EQ(Collect().scenes.size(), 2);
  EXPECT_THAT(Collect().not_found, ElementsAre("gone"));
  EXPECT_THAT(Collect().left_out, ElementsAre("audio2/c.wav"));
  settings_.exporting.icon = "assets/audio2/c.wav";
  EXPECT_THAT(Collect().left_out, testing::IsEmpty());
}

TEST_F(GameFilesTest, NeedsAStartScene) {
  settings_.start_scene = "scenes/gone.scene.json";
  EXPECT_FALSE(CollectGameFiles(files_, settings_).ok());
}

TEST_F(GameFilesTest, ReportsDamagedFiles) {
  AddScene("scenes/main.scene.json", "{");
  files_.read_scene = [this](const std::string& path) {
    return StatusOr<std::string>(scenes_.at(path));
  };
  const Status status = CollectGameFiles(files_, settings_).status();
  EXPECT_THAT(status.message(), testing::StartsWith("scenes/main.scene.json"));
}

}  // namespace
}  // namespace moengine
