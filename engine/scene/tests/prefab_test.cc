#include "moengine/scene/prefab.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "moengine/reflect/fields.h"
#include "moengine/scene/scene_file.h"
#include "test_components.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::Not;

class PrefabTest : public testing::Test {
 protected:
  PrefabTest() { RegisterTestComponents(components_); }

  // Saves `scene` as the prefab called `name`, replacing an older one.
  AssetRef Save(const Scene& scene, const std::string& name) {
    const auto it = assets_.try_emplace(name, AssetId::Random()).first;
    const StatusOr<std::string> text = WritePrefab(scene);
    EXPECT_TRUE(text.ok()) << text.status();
    files_[it->second] = *text;
    library_.Clear();
    return {.id = it->second, .path = name};
  }

  Entity Add(Scene& scene, const AssetRef& asset, const char* name,
             Entity parent = kNullEntity) {
    const StatusOr<std::shared_ptr<const Prefab>> prefab = library_.Load(asset);
    EXPECT_TRUE(prefab.ok()) << prefab.status();
    const StatusOr<Entity> root =
        scene.Instantiate(*prefab, asset, EntityId::Random(), name, parent);
    EXPECT_TRUE(root.ok()) << root.status();
    return *root;
  }

  LoadedScene Load(const std::string& text) {
    StatusOr<LoadedScene> loaded = ParseScene(components_, text, &library_);
    EXPECT_TRUE(loaded.ok()) << loaded.status();
    return *std::move(loaded);
  }
  LoadedScene Reload(const Scene& scene) {
    const StatusOr<std::string> text = WriteScene(scene);
    EXPECT_TRUE(text.ok()) << text.status();
    LoadedScene loaded = Load(*text);
    EXPECT_EQ(*WriteScene(*loaded.scene), *text);
    return loaded;
  }

  // The first entity with this name.
  static Entity Find(const Scene& scene, std::string_view name) {
    for (const Entity entity : scene.InOrder()) {
      if (scene.TryGet<Name>(entity)->name == name) return entity;
    }
    return kNullEntity;
  }
  // Names in order, indented by depth.
  static std::vector<std::string> Outline(const Scene& scene) {
    std::vector<std::string> result;
    for (const Entity entity : scene.InOrder()) {
      std::string line = scene.TryGet<Name>(entity)->name;
      for (Entity e = scene.Parent(entity); e != kNullEntity;
           e = scene.Parent(e)) {
        line.insert(0, "-");
      }
      result.push_back(line);
    }
    return result;
  }

  // body (Health 50) with a turret, which follows the body and has a barrel.
  struct Tank {
    explicit Tank(const ComponentRegistry& components) : scene(components) {
      body = scene.Create("body");
      turret = scene.Create("turret", body);
      barrel = scene.Create("barrel", turret);
      scene.Set<Health>(body, {.points = 50});
      scene.Set<Follow>(turret, {.target = scene.Id(body),
                                 .others = {scene.Id(barrel)},
                                 .distance = 2});
      scene.Set<Health>(barrel, {.points = 5, .note = "steel"});
      scene.Edit<Name>(body, [](Name& name) { name.tags = {"vehicle"}; });
    }
    Scene scene;
    Entity body, turret, barrel;
  };

  ComponentRegistry components_;
  std::map<std::string, AssetId> assets_;
  std::map<AssetId, std::string> files_;
  PrefabLibrary library_{
      components_, [this](const AssetRef& asset) -> StatusOr<std::string> {
        const auto it = files_.find(asset.id);
        if (it != files_.end()) return it->second;
        return Status(StatusCode::kNotFound, "no such file");
      }};
};

TEST_F(PrefabTest, CopiesEverythingAndRedirectsReferences) {
  Tank tank(components_);
  tank.scene.SetUnknown(tank.barrel, {{"Warp", {.version = 2, .data = 7}}});
  const AssetRef asset = Save(tank.scene, "tank");
  Scene scene(components_);
  const Entity a = Add(scene, asset, "A");
  const Entity b = Add(scene, asset, "B", a);
  EXPECT_THAT(Outline(scene), ElementsAre("A", "-turret", "--barrel", "-B",
                                          "--turret", "---barrel"));
  const Entity turret = scene.Children(b)[0];
  const Entity barrel = scene.Children(turret)[0];
  EXPECT_EQ(scene.TryGet<Follow>(turret)->target, scene.Id(b));
  EXPECT_THAT(scene.TryGet<Follow>(turret)->others,
              ElementsAre(scene.Id(barrel)));
  EXPECT_EQ(scene.TryGet<Health>(barrel)->note, "steel");
  EXPECT_THAT(scene.TryGet<Name>(b)->tags, ElementsAre("vehicle"));
  EXPECT_EQ(scene.Unknown(barrel).at("Warp").data, 7);

  EXPECT_EQ(scene.TryGetMember(barrel)->root, b);
  EXPECT_NE(scene.TryGetInstance(b), nullptr);
  EXPECT_EQ(scene.TryGetInstance(barrel), nullptr);
  EXPECT_EQ(scene.FindMember(b, tank.scene.Id(tank.barrel)), barrel);
  EXPECT_EQ(scene.FindMember(b, tank.scene.Id(tank.body)), b);
  EXPECT_EQ(scene.FindMember(b, EntityId::Random()), kNullEntity);
}

TEST_F(PrefabTest, RefusesAnIdInUseWithoutAddingAnything) {
  const Tank tank(components_);
  const AssetRef asset = Save(tank.scene, "tank");
  Scene scene(components_);
  const EntityId id = scene.Id(Add(scene, asset, "A"));
  EXPECT_EQ(
      scene.Instantiate(*library_.Load(asset), asset, id, "B").status().code(),
      StatusCode::kAlreadyExists);
  EXPECT_FALSE(
      scene.Instantiate(*library_.Load(asset), asset, EntityId(), "B").ok());
  EXPECT_EQ(scene.size(), 3);
}

TEST_F(PrefabTest, SavesOnlyDifferences) {
  const Tank tank(components_);
  const AssetRef asset = Save(tank.scene, "tank");
  Scene scene(components_);
  const Entity root = Add(scene, asset, "A");
  const auto saved = [&] {
    Json json = *ParseJson(*WriteScene(scene));
    json = json["entities"][0];
    json.erase("id");
    json.erase("prefab");
    return json;
  };
  EXPECT_EQ(saved(), Json({{"name", "A"}, {"parent", nullptr}}));

  const Entity turret = scene.Children(root)[0];
  scene.Edit<Follow>(turret, [](Follow& follow) { follow.distance = 0.1f; });
  scene.Edit<Transform>(root, [](Transform& t) { t.position.y = 1; });
  scene.Remove<Health>(scene.Children(turret)[0]);
  EXPECT_EQ(
      saved(),
      Json({{"name", "A"},
            {"parent", nullptr},
            {"components", {{"Transform", {{"position", {0, 1, 0}}}}}},
            {"overrides",
             {{tank.scene.Id(tank.turret).ToString(),
               // The default of the component, but not the prefab's value.
               {{"components", {{"Follow", {{"distance", 0.1}}}}}}},
              {tank.scene.Id(tank.barrel).ToString(),
               {{"removed_components", Json::array({"Health"})}}}}}}));
}

TEST_F(PrefabTest, TellsWhatThePrefabHas) {
  const Tank tank(components_);
  const AssetRef asset = Save(tank.scene, "tank");
  Scene scene(components_);
  const Entity root = Add(scene, asset, "A");
  const Entity turret = scene.Children(root)[0];
  const StructInfo& follow = *components_.types().Find<Follow>();
  const StructInfo& health = *components_.types().Find<Health>();
  // With the references of the copy, nothing differs.
  EXPECT_EQ(*FieldsInPrefab(scene, turret, follow),
            *scene.GetComponent(turret, follow));
  scene.Edit<Follow>(turret, [](Follow& value) {
    value.distance = 9;
    value.target = EntityId();
  });
  const Json fields = *FieldsInPrefab(scene, turret, follow);
  EXPECT_EQ(fields["distance"], 2);
  EXPECT_EQ(fields["target"], scene.Id(root).ToString());

  // Removed from the copy, added to the copy, and no copy.
  scene.Remove<Health>(root);
  EXPECT_EQ((*FieldsInPrefab(scene, root, health))["points"], 50);
  scene.Set<Health>(turret, {});
  EXPECT_EQ(FieldsInPrefab(scene, turret, health).status().code(),
            StatusCode::kNotFound);
  const Entity other = scene.Create("other", root);
  scene.Set<Health>(other, {});
  EXPECT_EQ(FieldsInPrefab(scene, other, health).status().code(),
            StatusCode::kNotFound);

  // A missing prefab.
  const std::string text = *WriteScene(scene);
  files_.clear();
  library_.Clear();
  const LoadedScene loaded = Load(text);
  EXPECT_EQ(FieldsInPrefab(*loaded.scene, loaded.scene->Roots()[0], health)
                .status()
                .code(),
            StatusCode::kNotFound);
}

TEST_F(PrefabTest, RestoresEveryKindOfOverride) {
  Tank tank(components_);
  tank.scene.SetUnknown(tank.barrel, {{"Warp", {.version = 1, .data = 7}},
                                      {"Woof", {.version = 1, .data = 8}}});
  const AssetRef asset = Save(tank.scene, "tank");
  Scene scene(components_);
  const Entity root = Add(scene, asset, "A");
  const Entity turret = scene.Children(root)[0];
  const Entity barrel = scene.Children(turret)[0];
  scene.Edit<Name>(root, [](Name& name) { name.tags.clear(); });
  scene.Set<Name>(turret, {.name = "gun", .tags = {"x"}});
  scene.Edit<Health>(root, [](Health& health) { health.points = 1; });
  scene.Set<Marker>(barrel, {});
  scene.Remove<Follow>(turret);
  scene.SetUnknown(barrel, {{"Warp", {.version = 1, .data = 9}}});
  const Entity added = scene.Create("flag", barrel);
  scene.Set<Follow>(added, {.target = scene.Id(turret)});

  const LoadedScene loaded = Reload(scene);
  const Scene& copy = *loaded.scene;
  EXPECT_THAT(Outline(copy), ElementsAre("A", "-gun", "--barrel", "---flag"));
  const Entity new_root = copy.Roots()[0];
  const Entity new_turret = Find(copy, "gun");
  const Entity new_barrel = Find(copy, "barrel");
  EXPECT_THAT(copy.TryGet<Name>(new_root)->tags, IsEmpty());
  EXPECT_THAT(copy.TryGet<Name>(new_turret)->tags, ElementsAre("x"));
  EXPECT_EQ(copy.TryGet<Health>(new_root)->points, 1);
  EXPECT_NE(copy.TryGet<Marker>(new_barrel), nullptr);
  EXPECT_EQ(copy.TryGet<Health>(new_barrel)->points, 5);
  EXPECT_EQ(copy.TryGet<Follow>(new_turret), nullptr);
  EXPECT_EQ(copy.Unknown(new_barrel).size(), 1);
  EXPECT_EQ(copy.Unknown(new_barrel).at("Warp").data, 9);
  EXPECT_EQ(copy.TryGet<Follow>(Find(copy, "flag"))->target,
            copy.Id(new_turret));
}

TEST_F(PrefabTest, RestoresRemovedParts) {
  const Tank tank(components_);
  const AssetRef asset = Save(tank.scene, "tank");
  Scene scene(components_);
  const Entity root = Add(scene, asset, "A");
  scene.Destroy(scene.Children(root)[0]);
  EXPECT_THAT(Outline(*Reload(scene).scene), ElementsAre("A"));
  // The barrel below it is not mentioned.
  EXPECT_EQ((*ParseJson(*WriteScene(scene)))["entities"][0]["removed"].size(),
            1);
}

TEST_F(PrefabTest, UpdatesInstancesExceptForOverrides) {
  Tank tank(components_);
  const AssetRef asset = Save(tank.scene, "tank");
  Scene scene(components_);
  const Entity plain = Add(scene, asset, "plain");
  const Entity changed = Add(scene, asset, "changed");
  scene.Edit<Health>(changed, [](Health& health) { health.points = 1; });
  EXPECT_EQ(scene.TryGet<Health>(plain)->points, 50);

  tank.scene.Set<Health>(tank.body, {.points = 60, .note = "new"});
  tank.scene.Destroy(tank.barrel);
  tank.scene.Create("radar", tank.turret);
  Save(tank.scene, "tank");

  const LoadedScene loaded = Load(*WriteScene(scene));
  const Scene& updated = *loaded.scene;
  EXPECT_THAT(Outline(updated), ElementsAre("plain", "-turret", "--radar",
                                            "changed", "-turret", "--radar"));
  EXPECT_EQ(updated.TryGet<Health>(updated.Roots()[0])->points, 60);
  EXPECT_EQ(updated.TryGet<Health>(updated.Roots()[1])->points, 1);
  // Only the field was overridden, not the component.
  EXPECT_EQ(updated.TryGet<Health>(updated.Roots()[1])->note, "new");
}

TEST_F(PrefabTest, NestsWithOverridesOnEachLevel) {
  Tank tank(components_);
  const AssetRef tank_asset = Save(tank.scene, "tank");
  Scene platoon(components_);
  const Entity group = platoon.Create("group");
  Add(platoon, tank_asset, "first", group);
  const Entity second = Add(platoon, tank_asset, "second", group);
  platoon.Edit<Health>(second, [](Health& health) { health.points = 51; });
  platoon.Create("flag", platoon.Children(second)[0]);
  const AssetRef platoon_asset = Save(platoon, "platoon");
  EXPECT_EQ((*library_.Load(platoon_asset))->depth, 2);

  Scene scene(components_);
  const Entity root = Add(scene, platoon_asset, "P");
  const Entity flag = Find(scene, "flag");
  scene.Set<Marker>(flag, {});
  scene.Edit<Health>(Find(scene, "first"),
                     [](Health& health) { health.points = 52; });
  // Everything belongs to the outermost instance.
  EXPECT_EQ(scene.TryGetMember(flag)->root, root);
  EXPECT_EQ(scene.TryGetInstance(Find(scene, "second")), nullptr);

  // A change of the innermost prefab reaches everything.
  tank.scene.Edit<Health>(
      tank.body, [](Health& health) { health = {.points = 99, .note = "n"}; });
  tank.scene.Edit<Health>(tank.barrel,
                          [](Health& health) { health.points = 98; });
  Save(tank.scene, "tank");
  const LoadedScene loaded = Reload(scene);
  const Scene& updated = *loaded.scene;
  EXPECT_THAT(Outline(updated),
              ElementsAre("P", "-first", "--turret", "---barrel", "-second",
                          "--turret", "---barrel", "---flag"));
  EXPECT_EQ(updated.TryGet<Health>(Find(updated, "first"))->points, 52);
  EXPECT_EQ(updated.TryGet<Health>(Find(updated, "second"))->points, 51);
  EXPECT_EQ(updated.TryGet<Health>(Find(updated, "second"))->note, "n");
  EXPECT_EQ(updated.TryGet<Health>(Find(updated, "barrel"))->points, 98);
  EXPECT_NE(updated.TryGet<Marker>(Find(updated, "flag")), nullptr);
}

TEST_F(PrefabTest, KeepsEverythingWhileAPrefabIsMissing) {
  const Tank tank(components_);
  const AssetRef asset = Save(tank.scene, "tank");
  Scene scene(components_);
  const Entity root = Add(scene, asset, "A");
  const Entity turret = scene.Children(root)[0];
  scene.Edit<Transform>(root, [](Transform& t) { t.position = {1, 2, 3}; });
  scene.Edit<Name>(root, [](Name& name) { name.tags = {"mine"}; });
  scene.Edit<Follow>(turret, [](Follow& follow) { follow.distance = 9; });
  scene.Destroy(scene.Children(turret)[0]);
  scene.Create("flag", turret);
  const std::string before = *WriteScene(scene);

  const std::map<AssetId, std::string> files = std::exchange(files_, {});
  library_.Clear();
  const LoadedScene without = Load(before);
  EXPECT_THAT(Outline(*without.scene), ElementsAre("A", "-flag"));
  EXPECT_THAT(without.warnings,
              testing::Contains(HasSubstr("prefab \"tank\": not_found")));
  EXPECT_EQ(Vec3(without.scene->WorldMatrix(without.scene->Roots()[0])[3]),
            Vec3(1, 2, 3));
  const std::string saved_without = *WriteScene(*without.scene);
  EXPECT_EQ(saved_without, before);

  files_ = files;
  library_.Clear();
  const LoadedScene with = Load(saved_without);
  EXPECT_THAT(Outline(*with.scene), ElementsAre("A", "-turret", "--flag"));
  // The turret refers to the barrel, which was removed.
  EXPECT_THAT(with.warnings,
              ElementsAre(HasSubstr("\"turret\": Follow: no entity has ID")));
}

TEST_F(PrefabTest, KeepsOverridesOfPartsThatAreMissing) {
  Tank tank(components_);
  const AssetRef asset = Save(tank.scene, "tank");
  const std::string original = files_.at(asset.id);
  Scene scene(components_);
  const Entity a = Add(scene, asset, "A");
  const Entity turret = scene.Children(a)[0];
  scene.Edit<Follow>(turret, [](Follow& follow) { follow.distance = 9; });
  scene.Create("flag", turret);
  const Entity b = Add(scene, asset, "B");
  scene.Destroy(scene.Children(scene.Children(b)[0])[0]);
  const std::string before = *WriteScene(scene);

  tank.scene.Destroy(tank.turret);
  Save(tank.scene, "tank");
  const LoadedScene without = Load(before);
  EXPECT_THAT(Outline(*without.scene), ElementsAre("A", "-flag", "B"));
  EXPECT_EQ(without.warnings.size(), 2);  // The overrides, and the parent.
  EXPECT_EQ(*WriteScene(*without.scene), before);

  // Unless the child gets another parent.
  const Entity flag = Find(*without.scene, "flag");
  ASSERT_EQ(without.scene->SetParent(flag, kNullEntity), OkStatus());
  ASSERT_EQ(without.scene->SetParent(flag, without.scene->Roots()[0]),
            OkStatus());
  EXPECT_THAT(*WriteScene(*without.scene), Not(HasSubstr("parent_in_prefab")));

  files_[asset.id] = original;
  library_.Clear();
  EXPECT_THAT(
      Outline(*Load(before).scene),
      ElementsAre("A", "-turret", "--barrel", "--flag", "B", "-turret"));
}

TEST_F(PrefabTest, UpgradesOverridesThatAreKept) {
  const std::string part = EntityId::Random().ToString();
  const std::string text =
      R"({"format":"moengine.scene","version":1,"entities":[{"id":")" +
      EntityId::Random().ToString() +
      R"(","name":"A","parent":null,"prefab":{"id":")" +
      AssetId::Random().ToString() + R"("},"overrides":{")" + part +
      R"(":{"components":{"Health":{"hp":3},"Warp":1}}}}],)" +
      R"("component_versions":{"Warp":5}})";
  const LoadedScene loaded = Load(text);
  const Json saved = *ParseJson(*WriteScene(*loaded.scene));
  EXPECT_EQ(saved["component_versions"], Json({{"Health", 2}, {"Warp", 5}}));
  EXPECT_EQ(saved["entities"][0]["overrides"][part]["components"],
            Json({{"Health", {{"points", 3}}}, {"Warp", 1}}));
}

TEST_F(PrefabTest, KeepsPartsInPlaceUntilUnpacked) {
  const Tank tank(components_);
  const AssetRef asset = Save(tank.scene, "tank");
  Scene scene(components_);
  const Entity root = Add(scene, asset, "A");
  const Entity turret = scene.Children(root)[0];
  const Entity other = scene.Create("other");
  EXPECT_THAT(scene.SetParent(turret, other).message(), HasSubstr("unpack"));
  // The instance as a whole can move, and others can become its children.
  EXPECT_EQ(scene.SetParent(root, other), OkStatus());
  EXPECT_EQ(scene.SetParent(root, kNullEntity), OkStatus());
  EXPECT_EQ(scene.SetParent(other, turret), OkStatus());

  scene.UnpackInstance(root);
  EXPECT_EQ(scene.TryGetInstance(root), nullptr);
  EXPECT_EQ(scene.TryGetMember(turret), nullptr);
  EXPECT_EQ(scene.SetParent(turret, kNullEntity), OkStatus());
  EXPECT_THAT(*WriteScene(scene), Not(HasSubstr("prefab")));
  Reload(scene);
}

TEST_F(PrefabTest, RefusesCycles) {
  Scene a(components_);
  const Entity a_root = a.Create("a");
  const AssetRef a_asset = Save(a, "a");
  Scene b(components_);
  Add(b, a_asset, "in b", b.Create("b"));
  const AssetRef b_asset = Save(b, "b");
  Add(a, b_asset, "in a", a_root);
  Save(a, "a");
  EXPECT_THAT(library_.Load(a_asset).status().message(),
              HasSubstr("prefab \"a\": the prefab contains itself"));

  // A scene remains usable.
  const std::string text =
      R"({"format":"moengine.scene","version":1,"entities":[{"id":")" +
      EntityId::Random().ToString() + R"(","name":"A","prefab":{"id":")" +
      a_asset.id.ToString() + R"("}}]})";
  const LoadedScene loaded = Load(text);
  EXPECT_EQ(loaded.scene->size(), 1);
  EXPECT_THAT(loaded.warnings, ElementsAre(HasSubstr("contains itself")));
}

TEST_F(PrefabTest, LimitsDepthAndSize) {
  // Each contains 10 of the one before.
  Scene leaf(components_);
  leaf.Create("leaf");
  AssetRef last = Save(leaf, "0");
  Status status;
  for (int level = 1; level <= 5; ++level) {
    Scene scene(components_);
    const Entity root = scene.Create("root");
    // Written by hand, since the library would refuse the last level.
    const StatusOr<std::string> text = WritePrefab(scene);
    Json json = *ParseJson(*text);
    for (int i = 0; i < 10; ++i) {
      json["entities"].push_back({{"id", EntityId::Random().ToString()},
                                  {"name", "x"},
                                  {"parent", scene.Id(root).ToString()},
                                  {"prefab", AssetRefToJson(last)}});
    }
    last = {.id = AssetId::Random(), .path = std::to_string(level)};
    files_[last.id] = *WriteJson(json, JsonStyle::kPretty);
    library_.Clear();
    status = library_.Load(last).status();
    EXPECT_EQ(status.ok(), level < 5) << status;
  }
  EXPECT_EQ(status.code(), StatusCode::kResourceExhausted);

  // A chain, loaded from both ends.
  last = Save(leaf, "chain 1");
  for (int depth = 2; depth <= kMaxPrefabDepth; ++depth) {
    Scene scene(components_);
    Add(scene, last, "x", scene.Create("root"));
    last = Save(scene, "chain " + std::to_string(depth));
  }
  EXPECT_TRUE(library_.Load(last).ok());
  Scene scene(components_);
  Add(scene, last, "x", scene.Create("root"));
  last = Save(scene, "too deep");
  EXPECT_EQ(library_.Load(last).status().code(),
            StatusCode::kResourceExhausted);
  library_.Clear();
  ASSERT_TRUE(library_.Load({.id = assets_.at("chain 16"), .path = "x"}).ok());
  EXPECT_EQ(library_.Load(last).status().code(),
            StatusCode::kResourceExhausted);
}

TEST_F(PrefabTest, NeedsExactlyOneRoot) {
  Scene scene(components_);
  EXPECT_FALSE(WritePrefab(scene).ok());
  scene.Create("a");
  const std::string one = *WritePrefab(scene);
  scene.Create("b");
  EXPECT_FALSE(WritePrefab(scene).ok());
  std::string two = *WriteScene(scene);
  two.replace(two.find("moengine.scene"), 14, "moengine.prefab");
  EXPECT_THAT(ParsePrefab(components_, two, nullptr).status().message(),
              HasSubstr("exactly one root"));
  EXPECT_TRUE(ParsePrefab(components_, one, nullptr).ok());
  EXPECT_THAT(ParseScene(components_, one).status().message(),
              HasSubstr("not a scene, but moengine.prefab"));
}

TEST_F(PrefabTest, RefusesBadInstances) {
  const Tank tank(components_);
  const AssetRef asset = Save(tank.scene, "tank");
  const std::string turret = tank.scene.Id(tank.turret).ToString();
  const auto error = [&](const Json& more, bool known = true) {
    Json entity = {{"id", EntityId::Random().ToString()}, {"name", "A"}};
    entity["prefab"] = {
        {"id", (known ? asset.id : AssetId::Random()).ToString()}};
    entity.update(more);
    const Json root = {{"format", "moengine.scene"},
                       {"version", 1},
                       {"entities", Json::array({entity})}};
    return ParseScene(components_, root.dump(), &library_).status().message();
  };
  EXPECT_EQ(error(Json::object()), "");
  EXPECT_THAT(error({{"prefab", nullptr}}), HasSubstr("needs an ID"));
  EXPECT_THAT(error({{"prefab", 3}}), HasSubstr("prefab: expected null or"));
  EXPECT_THAT(error({{"parent_in_prefab", turret}}),
              HasSubstr("needs a parent that is a prefab instance"));
  for (const bool known : {true, false}) {
    EXPECT_THAT(error({{"overrides", 1}}, known),
                HasSubstr("\"overrides\" must be an object"));
    EXPECT_NE(error({{"overrides", {{turret, 1}}}}, known), "");
    EXPECT_NE(error({{"overrides", {{"x", Json::object()}}}}, known), "");
    EXPECT_THAT(error({{"removed", {{"a", 1}}}}, known),
                HasSubstr("must be a list of strings"));
    EXPECT_NE(error({{"removed", {"x"}}}, known), "");
    EXPECT_THAT(error({{"removed_components", {1}}}, known),
                HasSubstr("must be a list of strings"));
    EXPECT_THAT(error({{"components", 1}}, known),
                HasSubstr("\"components\" must be an object"));
  }
  EXPECT_THAT(error({{"removed_components", Json::array({"Transform"})}}),
              HasSubstr("every entity needs"));
  EXPECT_THAT(
      error(
          {{"overrides",
            {{turret, {{"components", {{"Follow", {{"distance", "x"}}}}}}}}}}),
      HasSubstr("overrides of " + turret + ": Follow.distance: expected a"));
}

}  // namespace
}  // namespace moengine
