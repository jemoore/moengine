#include "moengine/editor/asset_commands.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "asset_files.h"
#include "md5.h"
#include "moengine/core/json.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/command_registry.h"
#include "moengine/editor/editor_session.h"
#include "moengine/editor/project.h"
#include "moengine/editor/scene_commands.h"
#include "moengine/runtime/game.h"
#include "moengine/scene/component_registry.h"
#include "moengine/scene/scene_file.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::Contains;
using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

Json Nothing() { return Json::object(); }

class AssetCommandsTest : public testing::Test {
 protected:
  AssetCommandsTest() {
    WriteRaw(directory_.path() / "project.json",
             R"({ "format": "moengine.project", "name": "Test" })");
    RegisterEngineComponents(components_);
    project_ = *Project::Open(directory_.path(), components_, logger_);
    session_ = std::make_unique<EditorSession>(EditorSession::Options{
        .files = project_->files(),
        .components = &components_,
        .read_prefab =
            [this](const AssetRef& asset) {
              return project_->ReadPrefab(asset);
            },
        .refresh_assets = [this] { return project_->RefreshAssets().status(); },
        .find_asset =
            [this](std::string_view path) {
              return FindAsset(*project_, path);
            }});
    RegisterSceneCommands(registry_);
    RegisterEditCommands(registry_);
    RegisterAssetCommands(registry_, project_, {});
    RegisterPrefabCommands(registry_, project_);
  }

  Json Run(std::string_view command, const Json& parameters = Nothing()) {
    const StatusOr<Json> result =
        registry_.Run(*session_, command, parameters, "test");
    EXPECT_EQ(result.status(), OkStatus()) << command << " " << parameters;
    return result.ok() ? *result : Json::object();
  }

  // Also checks that neither the scene nor a file has changed.
  std::string Fail(std::string_view command, const Json& parameters) {
    const std::string scene = Text();
    const std::vector<std::string> files = Files();
    const StatusOr<Json> result =
        registry_.Run(*session_, command, parameters, "test");
    EXPECT_FALSE(result.ok()) << command << " " << parameters;
    EXPECT_EQ(Text(), scene) << command << " " << parameters;
    EXPECT_EQ(Files(), files) << command << " " << parameters;
    return std::string(result.status().message());
  }

  std::string Text() const { return *WriteScene(session_->scene()); }

  // Everything but the cache, as "path: content".
  std::vector<std::string> Files() const {
    std::vector<std::string> files;
    const auto paths = project_->files().ListFiles("");
    for (const std::string& path : *paths) {
      if (path.starts_with(".moengine/cache")) continue;
      files.push_back(path + ": " + *project_->files().ReadFile(path));
    }
    return files;
  }

  std::string Create(std::string_view name, const Json& parent = nullptr,
                     const Json& components = Nothing()) {
    return Run("entity.create", {{"name", name},
                                 {"parent", parent},
                                 {"components", components}})["entity"];
  }

  Json Get(const Json& entity) {
    return Run("entity.get", {{"entity", entity}});
  }

  // The ID of the only entity with this name.
  Json Find(std::string_view name) {
    const Json list = Run("scene.query", {{"name", name}})["entities"];
    EXPECT_THAT(list, SizeIs(1)) << name;
    return list.empty() ? Json() : list[0]["entity"];
  }

  Json Instantiate(std::string_view prefab, std::string_view name) {
    return Run("prefab.instantiate",
               {{"prefab", prefab}, {"name", name}})["entity"];
  }

  std::filesystem::path Asset(std::string_view path) const {
    return directory_.path() / "assets" / path;
  }

  TempDir directory_;
  TempDir outside_;
  Logger logger_;
  ComponentRegistry components_;
  std::unique_ptr<Project> project_;
  std::unique_ptr<EditorSession> session_;
  CommandRegistry registry_;
};

// ---- Materials -------------------------------------------------------------

TEST_F(AssetCommandsTest, CreatesAndChangesMaterials) {
  const Json created =
      Run("material.create", {{"path", "materials/red.material.json"},
                              {"material", {{"base_color", {1, 0, 0, 1}}}}});
  EXPECT_EQ(created["file"], "assets/materials/red.material.json");
  ASSERT_THAT(created["assets"], SizeIs(1));
  EXPECT_EQ(created["assets"][0]["type"], "material");

  Run("material.set", {{"asset", "materials/red.material.json"},
                       {"fields", {{"roughness", 0.5}}}});
  const Json details =
      Run("asset.get", {{"asset", created["assets"][0]["asset"]["id"]}});
  EXPECT_EQ(details["fields"],
            Json({{"base_color", {1, 0, 0, 1}}, {"roughness", 0.5}}));
  EXPECT_EQ(details["asset"], created["assets"][0]["asset"]);
  EXPECT_EQ(details["type"], "material");

  EXPECT_THAT(
      Fail("material.create", {{"path", "materials/red.material.json"}}),
      HasSubstr("already exists"));
  EXPECT_THAT(Fail("material.create", {{"path", "red.json"}}),
              HasSubstr("ends with .material.json"));
  EXPECT_THAT(Fail("material.set", {{"asset", "materials/red.material.json"},
                                    {"fields", {{"rougness", 1}}}}),
              HasSubstr("did you mean \"roughness\"?"));
  Run("material.create",
      {{"path", "materials/red.material.json"}, {"overwrite", true}});
  EXPECT_EQ(
      Run("asset.get", {{"asset", "materials/red.material.json"}})["fields"],
      Nothing());
}

TEST_F(AssetCommandsTest, PathsOfAssetsAreEnough) {
  const Json mesh = Run("mesh.create", {{"path", "meshes/a.mesh.json"}});
  const Json material =
      Run("material.create", {{"path", "materials/a.material.json"}});
  const Json path = {{"path", "meshes/a.mesh.json"}};
  const Json entity =
      Run("entity.create",
          {{"name", "box"},
           {"components",
            {{"MeshRenderer",
              {{"mesh", path},
               {"materials",
                Json::array({{{"path", "materials/a.material.json"}}})}}}}}});
  const auto renderer = [&] {
    return Run("entity.get",
               {{"entity", entity["entity"]}})["components"]["MeshRenderer"];
  };
  EXPECT_EQ(renderer()["mesh"], mesh["assets"][0]["asset"]);
  EXPECT_EQ(renderer()["materials"][0], material["assets"][0]["asset"]);

  Run("component.set", {{"entity", entity["entity"]},
                        {"component", "MeshRenderer"},
                        {"fields", {{"mesh", nullptr}}}});
  Run("component.set", {{"entity", entity["entity"]},
                        {"component", "MeshRenderer"},
                        {"fields", {{"mesh", path}}}});
  EXPECT_EQ(renderer()["mesh"], mesh["assets"][0]["asset"]);
  EXPECT_THAT(Fail("component.set",
                   {{"entity", entity["entity"]},
                    {"component", "MeshRenderer"},
                    {"fields", {{"mesh", {{"path", "meshes/b.mesh.json"}}}}}}),
              HasSubstr("did you mean \"meshes/a.mesh.json\"?"));
  // Also in the parameters of commands.
  for (const char* const command : {"material.create", "material.set"}) {
    Json parameters = {{"path", "materials/b.material.json"}};
    const Json fields = {
        {"base_color_texture", {{"texture", {{"path", "gone.png"}}}}}};
    if (std::string_view(command) == "material.set") {
      parameters = {{"asset", "materials/a.material.json"}, {"fields", fields}};
    } else {
      parameters["material"] = fields;
    }
    EXPECT_THAT(Fail(command, parameters),
                HasSubstr("there is no asset \"gone.png\""));
  }
}

TEST_F(AssetCommandsTest, CreatesAndChangesMeshesAndSounds) {
  const Json mesh = Run(
      "mesh.create", {{"path", "meshes/ball.mesh.json"},
                      {"shape", {{"shape", "sphere"}, {"size", {2, 2, 2}}}}});
  ASSERT_THAT(mesh["assets"], SizeIs(1));
  EXPECT_EQ(mesh["assets"][0]["type"], "mesh");
  const Json sound =
      Run("sound.create", {{"path", "audio/jump.sound.json"},
                           {"sound", {{"tones", {{{"note", "A4"}}}}}}});
  EXPECT_EQ(sound["assets"][0]["type"], "audio");

  Run("mesh.set",
      {{"asset", "meshes/ball.mesh.json"}, {"fields", {{"segments", 8}}}});
  EXPECT_EQ(
      Run("asset.get", {{"asset", "meshes/ball.mesh.json"}})["fields"],
      Json({{"shape", "sphere"}, {"size", {2.0, 2.0, 2.0}}, {"segments", 8}}));

  // A file with a mistake is not written.
  EXPECT_THAT(Fail("mesh.create",
                   {{"path", "meshes/a.mesh.json"}, {"shape", {{"bevel", 1}}}}),
              HasSubstr("bevel"));
  EXPECT_FALSE(std::filesystem::exists(Asset("meshes/a.mesh.json")));
  EXPECT_THAT(Fail("mesh.set", {{"asset", "meshes/ball.mesh.json"},
                                {"fields", {{"shape", "ring"}}}}),
              HasSubstr("ring"));
  EXPECT_THAT(Fail("sound.create", {{"path", "audio/a.sound.json"}}),
              HasSubstr("there are none"));
  EXPECT_THAT(Fail("sound.set", {{"asset", "meshes/ball.mesh.json"},
                                 {"fields", {{"length", 1}}}}),
              HasSubstr("sound.create"));
  EXPECT_THAT(Fail("mesh.create", {{"path", "meshes/a.glb"}}),
              HasSubstr("ends with .mesh.json"));
}

// ---- Assets ----------------------------------------------------------------

TEST_F(AssetCommandsTest, ListsAssets) {
  EXPECT_EQ(Run("asset.list")["total"], 0);
  std::filesystem::create_directories(Asset(""));
  WriteRaw(Asset("a.material.json"), "{}");
  WriteRaw(Asset("b.material.json"), "{}");
  WriteRaw(Asset("c.lua"), "return {}");
  WriteRaw(Asset("d.lua"), "return {");
  Json list = Run("asset.list");
  EXPECT_EQ(list["total"], 3);
  EXPECT_EQ(list["next_offset"], nullptr);
  ASSERT_THAT(list["problems"], SizeIs(1));
  EXPECT_EQ(list["problems"][0]["file"], "assets/d.lua");
  EXPECT_EQ(list["problems"][0]["is_error"], true);

  list = Run("asset.list", {{"type", "material"}, {"limit", 1}});
  EXPECT_EQ(list["total"], 2);
  EXPECT_EQ(list["assets"][0]["asset"]["path"], "a.material.json");
  list = Run("asset.list",
             {{"type", "material"}, {"offset", list["next_offset"]}});
  EXPECT_EQ(list["assets"][0]["asset"]["path"], "b.material.json");
  EXPECT_EQ(list["next_offset"], nullptr);
  EXPECT_EQ(Run("asset.list", {{"path", "c."}})["total"], 1);

  // A file that could not be imported can be found, too.
  EXPECT_THAT(Run("asset.get", {{"asset", "d.lua"}})["problems"], SizeIs(1));
  EXPECT_THAT(Fail("asset.get", {{"asset", "a.materal.json"}}),
              HasSubstr("did you mean \"a.material.json\"?"));
}

TEST_F(AssetCommandsTest, ImportsFilesFromElsewhere) {
  const std::filesystem::path models =
      std::filesystem::path(MOENGINE_SHOWCASE_DIRECTORY) / "assets/models";
  const auto import = [&](const std::filesystem::path& from,
                          std::string_view to) {
    const std::u8string text = from.u8string();
    return Json{{"from", std::string(text.begin(), text.end())}, {"path", to}};
  };
  const Json result =
      Run("asset.import", import(models / "shapes.gltf", "m/shapes.gltf"));
  EXPECT_EQ(result["file"], "assets/m/shapes.gltf");
  EXPECT_THAT(result["assets"], testing::Not(IsEmpty()));
  EXPECT_EQ(ReadRaw(Asset("m/shapes.bin")), ReadRaw(models / "shapes.bin"));

  EXPECT_THAT(
      Fail("asset.import", import(models / "shapes.gltf", "m/shapes.gltf")),
      HasSubstr("already exists"));
  // With the same ID, so that references stay valid.
  Json again = import(models / "shapes.gltf", "m/shapes.gltf");
  again["overwrite"] = true;
  again["settings"] = {{"scale", 2}};
  EXPECT_EQ(Run("asset.import", again)["assets"], result["assets"]);
  EXPECT_EQ(Run("asset.get", {{"asset", "m/shapes.gltf"}})["settings"],
            Json({{"scale", 2}}));
  // The buffer is there already, and the same.
  Run("asset.import", import(models / "shapes.gltf", "m/other.gltf"));

  EXPECT_THAT(Fail("asset.import", import("shapes.gltf", "m/x.gltf")),
              HasSubstr("absolute"));
  EXPECT_THAT(Fail("asset.import", import(models / "shapes.bin", "m/x.bin")),
              HasSubstr("cannot be imported"));
  Fail("asset.import", import(models / "none.gltf", "m/x.gltf"));
  Fail("asset.import", import(models / "shapes.gltf", "../x.gltf"));
  Fail("asset.import", import(models / "shapes.gltf", ".x/x.gltf"));
  Fail("asset.import", import(models / "shapes.gltf", "x/.y/x.gltf"));
  // A file with a mistake is refused, even if it had the same one before.
  WriteRaw(outside_.path() / "bad.lua", "return {");
  std::filesystem::copy_file(outside_.path() / "bad.lua", Asset("bad.lua"));
  Json bad = import(outside_.path() / "bad.lua", "bad.lua");
  bad["overwrite"] = true;
  Run("asset.list");
  Fail("asset.import", bad);
  // But it does not get in the way of others.
  Run("material.create", {{"path", "a.material.json"}});
  // Not an image.
  Fail("asset.import", import(models / "shapes.bin", "m/x.png"));
}

TEST_F(AssetCommandsTest, ModelsBringOnlyWhatTheyMay) {
  std::filesystem::create_directories(outside_.path() / "sub");
  WriteRaw(outside_.path() / "secret.txt", "secret");
  WriteRaw(outside_.path() / "sub" / "a b.bin", "abcd");
  WriteRaw(outside_.path() / "secret.bin", "secret");
  const auto write = [&](std::string_view uri) {
    WriteRaw(outside_.path() / "sub" / "x.gltf",
             R"({ "asset": { "version": "2.0" }, "buffers": [{ "uri": ")" +
                 std::string(uri) + R"(", "byteLength": 4 }] })");
  };
  const Json request = {
      {"from", (outside_.path() / "sub" / "x.gltf").generic_string()},
      {"path", "x.gltf"}};
  write("a%20b.bin");
  Run("asset.import", request);
  EXPECT_EQ(ReadRaw(Asset("a b.bin")), "abcd");
  Json second = request;
  second["path"] = "y/x.gltf";
  write("../secret.bin");
  Fail("asset.import", second);
  WriteRaw(outside_.path() / "sub" / "secret.txt", "secret");
  write("secret.txt");
  Fail("asset.import", second);
}

TEST_F(AssetCommandsTest, OutsideFilesCanBeForbidden) {
  CommandRegistry registry;
  RegisterAssetCommands(registry, project_, {.allow_outside_files = false});
  WriteRaw(outside_.path() / "a.lua", "return {}");
  const StatusOr<Json> result =
      registry.Run(*session_, "asset.import",
                   {{"from", (outside_.path() / "a.lua").generic_string()},
                    {"path", "a.lua"}},
                   "test");
  EXPECT_EQ(result.status().code(), StatusCode::kPermissionDenied);
}

TEST_F(AssetCommandsTest, ChangesImportSettings) {
  std::filesystem::create_directories(Asset(""));
  std::filesystem::copy_file(
      std::filesystem::path(MOENGINE_SHOWCASE_DIRECTORY) /
          "assets/textures/checker.png",
      Asset("a.png"));
  EXPECT_TRUE(
      Run("asset.get", {{"asset", "a.png"}})["settings_schema"]["properties"]
          .contains("usage"));
  const Json changed = {{"asset", "a.png"},
                        {"settings", {{"usage", "data"}, {"max_size", 16}}}};
  const Json id =
      Run("asset.set_import_settings", changed)["assets"][0]["asset"]["id"];
  Run("asset.set_import_settings",
      {{"asset", id}, {"settings", {{"max_size", nullptr}}}});
  EXPECT_EQ(Run("asset.get", {{"asset", id}})["settings"],
            Json({{"usage", "data"}}));
  EXPECT_THAT(Fail("asset.set_import_settings",
                   {{"asset", id}, {"settings", {{"usge", "data"}}}}),
              HasSubstr("did you mean \"usage\"?"));
  EXPECT_THAT(Run("asset.list")["problems"], IsEmpty());
}

TEST_F(AssetCommandsTest, MovesFiles) {
  Run("material.create", {{"path", "a.material.json"}});
  Run("material.create", {{"path", "b.material.json"}});
  const Json id =
      Run("asset.get", {{"asset", "a.material.json"}})["asset"]["id"];
  const Json moved = Run("asset.move", {{"asset", "a.material.json"},
                                        {"path", "new/c.material.json"}});
  EXPECT_EQ(moved["file"], "assets/new/c.material.json");
  EXPECT_EQ(moved["assets"][0]["asset"]["id"], id);
  EXPECT_FALSE(std::filesystem::exists(Asset("a.material.json")));
  EXPECT_FALSE(std::filesystem::exists(Asset("a.material.json.meta")));

  Fail("asset.move", {{"asset", id}, {"path", "b.material.json"}});
  Fail("asset.move", {{"asset", id}, {"path", "c.txt"}});
  Fail("asset.move", {{"asset", id}, {"path", "c.lua"}});
}

TEST_F(AssetCommandsTest, DeletedAssetsCanComeBack) {
  const Json id =
      Run("material.create",
          {{"path", "a.material.json"}})["assets"][0]["asset"]["id"];
  Run("scene.create", {{"path", "main.scene.json"}});
  const Json materials = {{"materials", {{{"id", id}}}}};
  Create("x", nullptr, {{"MeshRenderer", materials}});
  EXPECT_THAT(Fail("asset.delete", {{"asset", id}}),
              HasSubstr("the open scene"));
  Run("scene.save");
  EXPECT_THAT(Run("asset.get", {{"asset", id}})["used_by"],
              ElementsAre("main.scene.json"));
  EXPECT_THAT(Fail("asset.delete", {{"asset", id}}),
              HasSubstr("main.scene.json"));

  const std::vector<std::string> before = Files();
  const Json deleted = Run("asset.delete", {{"asset", id}, {"force", true}});
  EXPECT_THAT(deleted["used_by"], ElementsAre("main.scene.json"));
  EXPECT_EQ(Run("asset.list")["total"], 0);
  EXPECT_FALSE(std::filesystem::exists(Asset("a.material.json.meta")));

  const Json restore = {{"trash_id", deleted["trash_id"]}};
  WriteRaw(Asset("a.material.json"), "{}");
  Run("asset.list");  // Gives it an ID.
  EXPECT_THAT(Fail("asset.restore", restore), HasSubstr("already exists"));
  Run("asset.delete", {{"asset", "a.material.json"}});
  EXPECT_EQ(Run("asset.restore", restore)["assets"][0]["asset"]["id"], id);
  EXPECT_THAT(Files(), testing::IsSupersetOf(before));
  EXPECT_THAT(Fail("asset.restore", restore), HasSubstr("in the trash"));
}

// ---- Prefabs ---------------------------------------------------------------

TEST_F(AssetCommandsTest, MakesPrefabs) {
  const std::string root =
      Create("robot", nullptr,
             {{"Transform", {{"position", {1, 2, 3}}, {"scale", {2, 2, 2}}}}});
  const std::string other = Create("other");
  const std::string arm = Create("arm", root);
  // References inside, to the outside, and from there.
  const auto refer_to = [&](const std::string& from, const Json& targets) {
    Json properties = Nothing();
    for (const auto& [name, target] : targets.items()) {
      properties[name] = {{"entity", target}};
    }
    Run("component.add",
        {{"entity", from},
         {"component", "Script"},
         {"fields", {{"scripts", {{{"properties", properties}}}}}}});
  };
  const auto target_of = [&](const Json& from, std::string_view name) {
    return Get(from)["components"]["Script"]["scripts"][0]["properties"][name]
                    ["entity"];
  };
  refer_to(root, {{"arm", arm}, {"other", other}});
  refer_to(other, {{"arm", arm}, {"root", root}});
  const std::string before = Text();

  const Json created =
      Run("prefab.create",
          {{"entity", root}, {"path", "prefabs/robot.prefab.json"}});
  EXPECT_EQ(created["entity"], root);
  EXPECT_EQ(created["prefab"]["path"], "prefabs/robot.prefab.json");
  const Json instance = Get(root);
  EXPECT_EQ(instance["prefab"]["id"], created["prefab"]["id"]);
  EXPECT_EQ(instance["world_position"], Json({1, 2, 3}));
  EXPECT_EQ(Get(Find("arm"))["is_prefab_part"], true);

  EXPECT_THAT(created["warnings"], SizeIs(1));
  EXPECT_EQ(target_of(root, "arm"), Find("arm"));
  EXPECT_EQ(target_of(root, "other"), other);
  EXPECT_EQ(target_of(other, "arm"), Find("arm"));
  EXPECT_EQ(target_of(other, "root"), root);

  // Others are at the origin, with the scale.
  const Json second = Instantiate("prefabs/robot.prefab.json", "second");
  EXPECT_EQ(Get(second)["world_position"], Json({0, 0, 0}));
  EXPECT_EQ(Get(second)["components"]["Transform"]["scale"], Json({2, 2, 2}));
  ASSERT_THAT(Get(second)["children"], SizeIs(1));
  EXPECT_EQ(target_of(second, "arm"), Get(second)["children"][0]);
  EXPECT_NE(target_of(second, "other"), other);

  Run("edit.undo");
  Run("edit.undo");
  EXPECT_EQ(Text(), before);
  EXPECT_TRUE(std::filesystem::exists(Asset("prefabs/robot.prefab.json")));
  Run("edit.redo");
  EXPECT_EQ(Get(root)["prefab"]["id"], created["prefab"]["id"]);

  EXPECT_THAT(Fail("prefab.create",
                   {{"entity", other}, {"path", "prefabs/robot.prefab.json"}}),
              HasSubstr("already exists"));
  EXPECT_THAT(Fail("prefab.create", {{"entity", other}, {"path", "x.json"}}),
              HasSubstr("ends with .prefab.json"));
  EXPECT_THAT(Fail("prefab.create",
                   {{"entity", Find("arm")}, {"path", "arm.prefab.json"}}),
              HasSubstr("prefab.unpack"));
  EXPECT_THAT(
      Fail("edit.batch",
           {{"commands",
             {{{"command", "prefab.create"},
               {"params", {{"entity", other}, {"path", "o.prefab.json"}}}}}}}),
      HasSubstr("not allowed in a batch"));
}

TEST_F(AssetCommandsTest, InstantiatesWithDifferences) {
  Run("prefab.create", {{"entity", Create("a")}, {"path", "a.prefab.json"}});
  const std::string parent = Create("parent");
  Create("child", parent);
  const Json made = Run(
      "prefab.instantiate",
      {{"prefab", "a.prefab.json"},
       {"parent", parent},
       {"index", 0},
       {"components",
        {{"Transform", {{"position", {1, 0, 0}}}}, {"Camera", Nothing()}}}});
  const Json entity = Get(made["entity"]);
  EXPECT_EQ(entity["name"], "a");
  EXPECT_EQ(entity["world_position"], Json({1, 0, 0}));
  EXPECT_TRUE(entity["components"].contains("Camera"));
  EXPECT_EQ(Get(parent)["children"][0], made["entity"]);

  // A prefab that another program adds is found.
  std::filesystem::copy_file(Asset("a.prefab.json"), Asset("b.prefab.json"));
  Instantiate("b.prefab.json", "b");
  EXPECT_THAT(Fail("prefab.instantiate", {{"prefab", "c.prefab.json"}}),
              HasSubstr("did you mean"));
  Run("material.create", {{"path", "m.material.json"}});
  EXPECT_THAT(Fail("prefab.instantiate", {{"prefab", "m.material.json"}}),
              HasSubstr("is not a prefab"));
}

TEST_F(AssetCommandsTest, AppliesOverridesToAllInstances) {
  const std::string first = Create("robot");
  Create("arm", first);
  Create("leg", first);
  Run("prefab.create", {{"entity", first}, {"path", "robot.prefab.json"}});
  const Json second = Instantiate("robot.prefab.json", "second");
  const Json third = Instantiate("robot.prefab.json", "third");
  Run("component.add", {{"entity", third},
                        {"component", "PointLight"},
                        {"fields", {{"intensity", 7}}}});

  // Everything that can be different, in the second.
  Run("entity.update",
      {{"entity", second},
       {"tags", {"tall"}},
       {"components",
        {{"Transform", {{"position", {5, 0, 0}}, {"scale", {1, 3, 1}}}},
         {"PointLight", {{"intensity", 2}}}}}});
  const Json parts = Get(second)["children"];
  ASSERT_THAT(parts, SizeIs(2));
  Run("component.add", {{"entity", parts[0]}, {"component", "Camera"}});
  Run("entity.delete", {{"entity", parts[1]}});
  const std::string hand = Create("hand", parts[0]);
  Create("finger", hand);
  const std::string unrelated = Create("unrelated");
  const Json revision = Get(unrelated)["revision"];
  const std::string before = Text();
  const Json result = Run("prefab.apply_overrides", {{"entity", second}});
  EXPECT_THAT(result["warnings"], IsEmpty());

  for (const Json& id : {Json(first), second, third}) {
    const Json robot = Get(id);
    EXPECT_EQ(robot["tags"], Json({"tall"}));
    EXPECT_EQ(robot["components"]["Transform"]["scale"], Json({1, 3, 1}));
    EXPECT_EQ(robot["components"]["PointLight"]["intensity"],
              id == third ? 7 : 2);
    ASSERT_THAT(robot["children"], SizeIs(1));
    const Json new_arm = Get(robot["children"][0]);
    EXPECT_TRUE(new_arm["components"].contains("Camera"));
    ASSERT_THAT(new_arm["children"], SizeIs(1));
    const Json new_hand = Get(new_arm["children"][0]);
    EXPECT_EQ(new_hand["name"], "hand");
    EXPECT_EQ(new_hand["is_prefab_part"], true);
    EXPECT_THAT(new_hand["children"], SizeIs(1));
  }
  EXPECT_EQ(Get(unrelated)["revision"], revision);
  // Except for name and place.
  EXPECT_EQ(Get(second)["name"], "second");
  EXPECT_EQ(Get(second)["world_position"], Json({5, 0, 0}));
  EXPECT_EQ(Get(first)["world_position"], Json({0, 0, 0}));
  EXPECT_EQ(Get(Instantiate("robot.prefab.json", "fourth"))["world_position"],
            Json({0, 0, 0}));

  // The same as after saving and opening.
  const std::string after = Text();
  Run("scene.save", {{"path", "a.scene.json"}});
  Run("edit.undo");
  Run("edit.undo");
  EXPECT_EQ(Text(), before);
  Run("edit.redo");
  Run("edit.redo");
  EXPECT_EQ(Text(), after);
  Run("scene.open", {{"path", "a.scene.json"}});
  EXPECT_EQ(Text(), after);
}

TEST_F(AssetCommandsTest, AppliesToPrefabsWithinPrefabs) {
  const std::string wheel = Create("wheel");
  Run("prefab.create", {{"entity", wheel}, {"path", "wheel.prefab.json"}});
  const std::string car = Create("car");
  Run("entity.reparent", {{"entity", wheel}, {"parent", car}});
  Run("prefab.create", {{"entity", car}, {"path", "car.prefab.json"}});
  const Json single = Instantiate("wheel.prefab.json", "single");
  Run("component.add", {{"entity", single}, {"component", "Camera"}});
  Run("prefab.apply_overrides", {{"entity", single}});
  EXPECT_TRUE(Get(Get(car)["children"][0])["components"].contains("Camera"));

  // The car still has a wheel that follows the prefab, also with overrides.
  const Json part = Get(car)["children"][0];
  Run("entity.update", {{"entity", part}, {"tags", {"front"}}});
  Run("prefab.apply_overrides", {{"entity", car}});
  Run("component.add", {{"entity", single}, {"component", "PointLight"}});
  Run("prefab.apply_overrides", {{"entity", single}});
  const Json other =
      Get(Get(Instantiate("car.prefab.json", "other"))["children"][0]);
  EXPECT_EQ(other["tags"], Json({"front"}));
  EXPECT_TRUE(other["components"].contains("PointLight"));

  // No prefab may contain itself.
  Run("entity.reparent",
      {{"entity", Instantiate("car.prefab.json", "x")}, {"parent", single}});
  EXPECT_THAT(Fail("prefab.apply_overrides", {{"entity", single}}),
              HasSubstr("contain itself"));
}

TEST_F(AssetCommandsTest, AppliesToTheFileAsItIsNow) {
  const std::string root = Create("robot");
  Run("prefab.create", {{"entity", root}, {"path", "robot.prefab.json"}});
  // Another program adds a part.
  Scene scene(components_);
  const Entity source = *scene.CreateWithId(EntityId::Random(), "robot");
  scene.Create("new", source);
  WriteRaw(Asset("robot.prefab.json"), *WritePrefab(scene));
  Run("component.add", {{"entity", root}, {"component", "Camera"}});
  Run("prefab.apply_overrides", {{"entity", root}});
  const Json other = Get(Instantiate("robot.prefab.json", "other"));
  EXPECT_THAT(other["children"], SizeIs(1));
  EXPECT_TRUE(other["components"].contains("Camera"));
}

TEST_F(AssetCommandsTest, RevertsOverrides) {
  const std::string root = Create("robot");
  Create("arm", root);
  Run("prefab.create", {{"entity", root}, {"path", "robot.prefab.json"}});
  const std::string parent = Create("parent");
  Create("sibling", parent);
  Run("entity.reparent", {{"entity", root}, {"parent", parent}, {"index", 0}});
  Run("entity.update",
      {{"entity", root},
       {"name", "mine"},
       {"tags", {"x"}},
       {"components",
        {{"Transform", {{"position", {1, 2, 3}}, {"scale", {4, 4, 4}}}},
         {"Camera", Nothing()}}}});
  Create("extra", root);
  Run("entity.delete", {{"entity", Get(root)["children"][0]}});
  Run("prefab.revert_overrides", {{"entity", root}});
  const Json robot = Get(root);
  EXPECT_EQ(robot["name"], "mine");
  EXPECT_THAT(robot["tags"], IsEmpty());
  EXPECT_EQ(robot["world_position"], Json({1, 2, 3}));
  EXPECT_EQ(robot["components"]["Transform"]["scale"], Json({1, 1, 1}));
  EXPECT_FALSE(robot["components"].contains("Camera"));
  ASSERT_THAT(robot["children"], SizeIs(1));
  EXPECT_EQ(Get(robot["children"][0])["name"], "arm");
  EXPECT_EQ(Get(parent)["children"][0], root);
}

TEST_F(AssetCommandsTest, UnpacksInstances) {
  const std::string root = Create("robot");
  Create("arm", root);
  Run("prefab.create", {{"entity", root}, {"path", "robot.prefab.json"}});
  const Json arm = Get(root)["children"][0];
  EXPECT_THAT(Fail("prefab.unpack", {{"entity", arm}}),
              HasSubstr("only a part of the instance " + root));
  EXPECT_THAT(Fail("prefab.revert_overrides", {{"entity", Create("x")}}),
              HasSubstr("not a prefab instance"));
  Run("prefab.unpack", {{"entity", root}});
  EXPECT_EQ(Get(root)["prefab"], nullptr);
  EXPECT_EQ(Get(arm)["is_prefab_part"], false);
  Run("edit.undo");
  EXPECT_EQ(Get(arm)["is_prefab_part"], true);
}

// Like CommandsTest.EveryEditCanBeUndone, for prefabs.
TEST_F(AssetCommandsTest, EveryEditOfPrefabsCanBeUndone) {
  std::mt19937 random(1);
  const auto pick = [&](size_t count) { return random() % count; };
  const auto any_entity = [&]() -> Json {
    const std::vector<Entity> all = session_->scene().InOrder();
    if (all.empty()) return nullptr;
    return session_->scene().Id(all[pick(all.size())]).ToString();
  };
  std::vector<std::string> prefabs;
  std::set<std::string> succeeded;
  std::vector<std::string> states = {Text()};
  for (int i = 0; states.size() <= 200; ++i) {
    const std::string path = std::to_string(i) + ".prefab.json";
    const Json entity = any_entity();
    std::vector<std::pair<std::string, Json>> choices = {
        {"entity.create",
         {{"name", std::to_string(i)}, {"parent", any_entity()}}},
        {"entity.delete", {{"entity", entity}}},
        {"entity.update",
         {{"entity", entity},
          {"tags", {std::to_string(i)}},
          {"components", {{"PointLight", {{"intensity", pick(9)}}}}}}},
        {"entity.reparent", {{"entity", entity}, {"parent", any_entity()}}},
        {"prefab.create", {{"entity", entity}, {"path", path}}},
        {"prefab.apply_overrides", {{"entity", entity}}},
        {"prefab.revert_overrides", {{"entity", entity}}},
        {"prefab.unpack", {{"entity", entity}}}};
    if (!prefabs.empty() && session_->scene().size() < 100) {
      choices.emplace_back("prefab.instantiate",
                           Json{{"prefab", prefabs[pick(prefabs.size())]},
                                {"parent", any_entity()}});
    }
    const auto& [name, parameters] = choices[pick(choices.size())];
    const std::vector<std::string> files = Files();
    const StatusOr<Json> result =
        registry_.Run(*session_, name, parameters, "test");
    if (!result.ok()) {
      ASSERT_EQ(Text(), states.back()) << name << result.status();
      ASSERT_EQ(Files(), files) << name << result.status();
      continue;
    }
    if (name == "prefab.create") prefabs.push_back(path);
    succeeded.insert(name);
    states.push_back(Text());
  }
  for (const auto& [name, command] : registry_.commands()) {
    if (name.starts_with("prefab.")) {
      EXPECT_THAT(succeeded, Contains(name));
    }
  }
  EXPECT_THAT(Run("asset.list")["problems"], IsEmpty());
  for (size_t i = states.size() - 1; i-- > 0;) {
    Run("edit.undo");
    ASSERT_EQ(Text(), states[i]) << i;
  }
  for (size_t i = 1; i < states.size(); ++i) {
    Run("edit.redo");
    ASSERT_EQ(Text(), states[i]) << i;
  }
}

TEST_F(AssetCommandsTest, FetchesEnvironments) {
  EXPECT_THAT(Fail("environment.fetch_polyhaven", {{"name", "sky_1"}}),
              HasSubstr("without access to the network"));

  // What Poly Haven would answer.
  const std::string sky = *FileSystem::Open(MOENGINE_SHOWCASE_DIRECTORY)
                               ->ReadFile("assets/environments/sky.hdr");
  std::string content = sky;
  std::vector<std::string> requests;
  CommandRegistry online;
  RegisterSceneCommands(online);
  RegisterAssetCommands(
      online, project_,
      {.download = [&](const std::string& url,
                       size_t) -> StatusOr<std::string> {
        requests.push_back(url);
        if (url.ends_with(".hdr")) return content;
        const Json file = {{"hdr",
                            {{"url", "https://dl.polyhaven.org/a.hdr"},
                             {"size", content.size()},
                             {"md5", Md5(content)}}}};
        return Json{{"hdri", {{"1k", file}, {"2k", file}}}}.dump();
      }});
  const auto fetch = [&](const Json& parameters) {
    return online.Run(*session_, "environment.fetch_polyhaven", parameters,
                      "test");
  };
  const StatusOr<Json> fetched = fetch({{"name", "sky_1"}});
  ASSERT_EQ(fetched.status(), OkStatus());
  EXPECT_EQ((*fetched)["file"], "assets/environments/sky_1_2k.hdr");
  EXPECT_EQ((*fetched)["assets"][0]["type"], "environment");
  EXPECT_THAT((*fetched)["problems"], IsEmpty());
  EXPECT_EQ(*project_->files().ReadFile("assets/environments/sky_1_2k.hdr"),
            sky);
  EXPECT_THAT(*project_->files().ReadFile(
                  "assets/environments/sky_1_2k.hdr.license.txt"),
              HasSubstr("CC0"));
  EXPECT_THAT(Run("asset.list")["problems"], IsEmpty());

  // Nothing is downloaded if it could not be saved.
  requests.clear();
  EXPECT_EQ(fetch({{"name", "sky_1"}}).status().code(),
            StatusCode::kAlreadyExists);
  EXPECT_FALSE(fetch({{"name", "sky_1"}, {"path", "a.png"}}).ok());
  EXPECT_FALSE(fetch({{"name", "sky_1"}, {"path", "../a.hdr"}}).ok());
  EXPECT_THAT(requests, IsEmpty());
  EXPECT_EQ(fetch({{"name", "sky_1"}, {"overwrite", true}}).status(),
            OkStatus());
  EXPECT_EQ(
      fetch({{"name", "sky_1"}, {"resolution", "1k"}, {"path", "night.hdr"}})
          .status(),
      OkStatus());

  // A file that cannot be imported leaves nothing behind.
  content = "no picture";
  const std::vector<std::string> before = Files();
  EXPECT_FALSE(fetch({{"name", "sky_2"}}).ok());
  EXPECT_EQ(Files(), before);
}

}  // namespace
}  // namespace moengine
