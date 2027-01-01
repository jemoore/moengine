#include "asset_panel.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <string_view>

#include "moengine/editor/project.h"
#include "moengine/renderer/components.h"
#include "ui_test.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

constexpr const char* kCube = "models/shapes.gltf#mesh/Cube";

// With the assets of the showcase project.
class AssetPanelTest : public EditorUiTest {
 protected:
  void SetUp() override {
    EditorUiTest::SetUp();
    const std::filesystem::path root = directory_.path() / "game";
    std::filesystem::create_directories(root / "assets");
    for (const std::string_view name : {"audio", "models", "textures"}) {
      std::filesystem::copy(
          std::filesystem::path(MOENGINE_SHOWCASE_DIRECTORY) / "assets" / name,
          root / "assets" / name,
          std::filesystem::copy_options::recursive |
              std::filesystem::copy_options::overwrite_existing);
    }
    Run("asset.list", Json::object());
    Frames(2);
    // It is behind the console.
    ImGui::SetWindowFocus("Assets");
    Frames(2);
  }

  AssetPanel& panel() { return ui_.parts().assets; }
  const AssetPipeline& assets() { return editor_.project()->assets(); }
  AssetId IdOf(std::string_view path) {
    for (const AssetInfo* const asset : assets().List()) {
      if (asset->path == path) return asset->id;
    }
    ADD_FAILURE() << path;
    return {};
  }
  void Search(std::u32string_view text) {
    // The one of this panel is the last.
    const auto& items = ui_.parts().host.items();
    const auto field = std::find_if(
        items.rbegin(), items.rend(),
        [](const ImGuiHost::Item& item) { return item.label == "##search"; });
    ASSERT_NE(field, items.rend());
    ClickAt((field->min + field->max) * 0.5f);
    Type(text);
  }
  std::string Material(const char* field) {
    const Json asset =
        Run("asset.get", {{"asset", panel().selected().ToString()}});
    return asset["fields"].contains(field) ? asset["fields"][field].dump() : "";
  }
  std::string Error() { return ui_.parts().commands.error(); }
};

TEST_F(AssetPanelTest, FindsAssets) {
  Search(U"cube");
  EXPECT_TRUE(IsShown(kCube));
  EXPECT_FALSE(IsShown("models/shapes.gltf#mesh/Sphere"));
  Click(kCube);
  EXPECT_EQ(panel().selected(), IdOf(kCube));
  // The 3D view, and a preview that is not empty.
  ASSERT_THAT(canvas_.views, SizeIs(2));
  EXPECT_THAT(canvas_.views[1].scene.objects, SizeIs(1));
}

TEST_F(AssetPanelTest, AddsToTheScene) {
  Search(U"cube");
  Click(kCube);
  Click("Add to scene");
  ASSERT_THAT(Names(), ElementsAre("Cube"));
  const Entity entity = scene().Roots()[0];
  EXPECT_EQ(scene().TryGet<MeshRenderer>(entity)->mesh.id, IdOf(kCube));
  EXPECT_THAT(ui_.parts().selection.ids(), ElementsAre(scene().Id(entity)));
}

TEST_F(AssetPanelTest, DragsIntoTheScene) {
  Search(U"cube");
  ViewportPanel& viewport = ui_.parts().viewport;
  // Below the horizon, where the ground is.
  const Vec2 place =
      viewport.image_min() + viewport.image_size() * Vec2(0.3f, 0.7f);
  Drag(MiddleOf(kCube), place);
  ASSERT_THAT(scene().Roots(), SizeIs(1));
  const Vec3 position = scene().TryGet<Transform>(scene().Roots()[0])->position;
  EXPECT_NEAR(position.y, 0, 1e-3f);
  // It is seen where it was dropped.
  const ViewportCamera& camera = viewport.camera();
  const Vec3 seen =
      glm::conjugate(camera.rotation()) * (position - camera.position());
  const Vec2 point =
      Vec2(seen.x, -seen.y) / -seen.z / std::tan(ViewportCamera::kFov / 2);
  const Vec2 size = viewport.image_size();
  const Vec2 pixel = viewport.image_min() + size * 0.5f + point * size.y * 0.5f;
  EXPECT_NEAR(pixel.x, place.x, 1);
  EXPECT_NEAR(pixel.y, place.y, 1);
}

TEST_F(AssetPanelTest, DragsToFields) {
  const EntityId id = Create("a");
  Run("component.add",
      {{"entity", id.ToString()}, {"component", "MeshRenderer"}});
  Frames(2);
  Click("a");
  Search(U"s");
  // ImGui does not tell the name of this one, which is the first below.
  const auto& items = ui_.parts().host.items();
  const ImGuiHost::Item header = *Find("MeshRenderer");
  const auto field =
      std::ranges::find_if(items, [&](const ImGuiHost::Item& item) {
        return item.min.y > header.max.y && item.min.x >= header.min.x;
      });
  ASSERT_NE(field, items.end());
  const Vec2 mesh = (field->min + field->max) * 0.5f;
  // A texture is no mesh.
  Drag(MiddleOf("textures/checker.png"), mesh);
  EXPECT_TRUE(scene().TryGet<MeshRenderer>(At(id))->mesh.id.is_nil());
  Drag(MiddleOf(kCube), mesh);
  EXPECT_EQ(scene().TryGet<MeshRenderer>(At(id))->mesh.id, IdOf(kCube));
}

TEST_F(AssetPanelTest, EditsMaterials) {
  Click("New material");
  ASSERT_FALSE(panel().selected().is_nil());
  EXPECT_EQ(assets().Find(panel().selected())->path,
            "materials/material_1.material.json");
  Frames(3);
  const Vec2 field = MiddleOf("Metallic");
  EXPECT_EQ(Material("metallic"), "");
  Drag(field, field + Vec2(60, 0));
  EXPECT_NE(Material("metallic"), "");
  EXPECT_NE(Material("metallic"), "0.0");
  // The name is free no more.
  Click("New material");
  EXPECT_EQ(assets().Find(panel().selected())->path,
            "materials/material_2.material.json");
}

TEST_F(AssetPanelTest, MakesMeshesAndSounds) {
  Click("New mesh");
  EXPECT_EQ(assets().Find(panel().selected())->path, "meshes/mesh_1.mesh.json");
  EXPECT_EQ(assets().Find(panel().selected())->type, AssetType::kMesh);
  Frames(3);
  const Vec2 field = MiddleOf("Top");
  Drag(field, field + Vec2(60, 0));
  EXPECT_NE(Material("top"), "");
  Click("New sound");
  EXPECT_EQ(assets().Find(panel().selected())->path,
            "audio/sound_1.sound.json");
  EXPECT_EQ(assets().Find(panel().selected())->type, AssetType::kAudio);
  EXPECT_EQ(Error(), "");
}

TEST_F(AssetPanelTest, KeepsWhatWasTypedWhenAnotherAssetIsSelected) {
  Click("New material");
  const std::string id = panel().selected().ToString();
  Search(U"");
  Frames(3);
  // This way, a slider becomes a text field.
  Hold(CommandKey());
  Click("Metallic");
  Hold(CommandKey(), false);
  Type(U"0.25");
  Click("audio/tone.wav");
  EXPECT_NE(panel().selected().ToString(), id);
  EXPECT_EQ(Run("asset.get", {{"asset", id}})["fields"]["metallic"], 0.25);
}

TEST_F(AssetPanelTest, ChangesImportSettings) {
  Search(U"checker");
  Click("textures/checker.png");
  Frames(2);
  const auto settings = [&] {
    return Run("asset.get",
               {{"asset", panel().selected().ToString()}})["settings"];
  };
  const Json before = settings();
  Click("Mipmaps");
  // Not before the user says so.
  EXPECT_EQ(settings(), before);
  Click("Revert");
  Click("Apply");
  EXPECT_EQ(settings(), before);
  Click("Mipmaps");
  Click("Apply");
  EXPECT_THAT(Error(), IsEmpty());
  EXPECT_EQ(settings()["mipmaps"], false);
}

TEST_F(AssetPanelTest, MovesAndDeletesFiles) {
  Search(U"checker");
  Click("textures/checker.png");
  const AssetId id = panel().selected();
  Click("Path");
  Hold(CommandKey());
  Press(Button::kA);
  Hold(CommandKey(), false);
  Type(U"textures/checker2.png");
  Press(Button::kEnter);
  Frames(2);
  ASSERT_TRUE(assets().Find(id));
  EXPECT_EQ(assets().Find(id)->path, "textures/checker2.png");
  Run("material.create",
      {{"path", "materials/a.material.json"},
       {"material",
        {{"base_color_texture",
          {{"texture",
            {{"id", id.ToString()}, {"path", "textures/checker2.png"}}}}}}}});
  Click("Delete file");
  EXPECT_THAT(Error(), HasSubstr("materials/a.material.json"));
  EXPECT_TRUE(assets().Find(id));
  Run("asset.delete", {{"asset", "materials/a.material.json"}});
  Click("Delete file");
  EXPECT_FALSE(assets().Find(id));
  EXPECT_TRUE(panel().selected().is_nil());
}

TEST_F(AssetPanelTest, ImportsDroppedFiles) {
  const std::filesystem::path file = directory_.path() / "Dropped.PNG";
  std::filesystem::copy(std::filesystem::path(MOENGINE_SHOWCASE_DIRECTORY) /
                            "assets/textures/checker.png",
                        file);
  ui_.Drop(file);
  Frames(2);
  EXPECT_THAT(Error(), IsEmpty());
  EXPECT_FALSE(IdOf("textures/Dropped.PNG").is_nil());
  ui_.Drop(directory_.path() / "none.txt");
  Frames(2);
  EXPECT_FALSE(Error().empty());
}

TEST_F(AssetPanelTest, SeesChangesWhenTheUserComesBack) {
  std::filesystem::copy(directory_.path() / "game/assets/textures/checker.png",
                        directory_.path() / "game/assets/textures/another.png");
  const size_t before = assets().List().size();
  Frames(5);
  EXPECT_EQ(assets().List().size(), before);
  ui_.Draw({.size = {1280, 800}, .is_focused = false});
  EXPECT_EQ(assets().List().size(), before);
  Frames(1);
  EXPECT_EQ(assets().List().size(), before + 1);
}

}  // namespace
}  // namespace moengine
