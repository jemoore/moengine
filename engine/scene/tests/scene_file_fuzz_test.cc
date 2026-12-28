// Feeds damaged scene files to the parser.
//
// Runs a fixed sequence, so that failures can be repeated. Set
// MOENGINE_FUZZ_ITERATIONS for a longer search, best with the asan preset.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "moengine/core/json.h"
#include "moengine/scene/prefab.h"
#include "moengine/scene/scene_file.h"
#include "test_components.h"

namespace moengine {
namespace {

int Iterations() {
  const char* const value = std::getenv("MOENGINE_FUZZ_ITERATIONS");
  return value ? static_cast<int>(std::strtol(value, nullptr, 10)) : 20'000;
}

class Mutator {
 public:
  explicit Mutator(std::mt19937& random) : random_(random) {}

  // Changes a few bytes, which mostly tests the JSON parser.
  std::string DamageText(std::string text) {
    for (size_t i = Below(4) + 1; i > 0 && !text.empty(); --i) {
      const size_t position = Below(text.size());
      switch (Below(4)) {
        case 0:
          text[position] = static_cast<char>(Below(256));
          break;
        case 1:
          text.erase(position, Below(20) + 1);
          break;
        case 2:
          text.insert(position, text.substr(Below(text.size()), Below(40)));
          break;
        default:
          text.resize(position);
      }
    }
    return text;
  }

  // Changes values and structure, which reaches everything behind the parser.
  void DamageJson(Json& root) {
    for (size_t i = Below(3) + 1; i > 0; --i) {
      std::vector<Json*> all;
      Collect(root, all);
      Json& target = *all[Below(all.size())];
      const Json other = *all[Below(all.size())];
      switch (Below(4)) {
        case 0:
          target = Interesting();
          break;
        case 1:
          target = other;
          break;
        case 2:
          if (target.is_array()) {
            target.push_back(other);
          } else if (target.is_object()) {
            target[RandomKey()] = other;
          }
          break;
        default:
          if (target.is_structured() && !target.empty()) {
            target.erase(std::next(target.begin(),
                                   static_cast<int>(Below(target.size()))));
          }
      }
    }
  }

 private:
  size_t Below(size_t limit) { return random_() % limit; }

  static void Collect(Json& value, std::vector<Json*>& all) {
    all.push_back(&value);
    if (!value.is_structured()) return;
    for (Json& child : value) Collect(child, all);
  }

  Json Interesting() {
    const std::vector<Json> values = {nullptr,
                                      true,
                                      0,
                                      -1,
                                      1,
                                      2,
                                      0.5,
                                      1e300,
                                      -1e39,
                                      3.4028235e38,
                                      1e-50,
                                      -0.0,
                                      "",
                                      "x",
                                      "\xE2\x82\xAC",
                                      kId,
                                      Json::array(),
                                      Json::object(),
                                      18446744073709551615U,
                                      Json::array({0, 0, 0, 1})};
    return values[Below(values.size())];
  }

  std::string RandomKey() {
    const std::vector<std::string> keys = {"id",
                                           "name",
                                           "parent",
                                           "tags",
                                           "components",
                                           "Health",
                                           "Follow",
                                           "Marker",
                                           "Warp",
                                           "Transform",
                                           "Name",
                                           "points",
                                           "overrides",
                                           "removed",
                                           "removed_components",
                                           "prefab",
                                           "parent_in_prefab",
                                           "position",
                                           "hp",
                                           "target",
                                           "others",
                                           "version",
                                           ""};
    return keys[Below(keys.size())];
  }

  static constexpr const char* kId = "00000000-0000-4000-8000-00000000000a";
  std::mt19937& random_;
};

class SceneFileFuzzTest : public testing::Test {
 protected:
  SceneFileFuzzTest() { RegisterTestComponents(components_); }

  // Returns a damaged version of `original`.
  std::string Damage(const std::string& original, int round) {
    if (round % 4 == 0) return mutator_.DamageText(original);
    Json json = *ParseJson(original);
    mutator_.DamageJson(json);
    return *WriteJson(json, JsonStyle::kCompact);
  }

  // If `text` is accepted, it can be saved, and saving again changes nothing.
  void Check(const std::string& text, PrefabLibrary* prefabs) {
    const StatusOr<LoadedScene> loaded = ParseScene(components_, text, prefabs);
    if (!loaded.ok()) {
      ASSERT_FALSE(loaded.status().message().empty()) << text;
      return;
    }
    ++accepted_;
    const StatusOr<std::string> first = WriteScene(*loaded->scene);
    ASSERT_TRUE(first.ok()) << first.status() << "\n" << text;
    const StatusOr<LoadedScene> again =
        ParseScene(components_, *first, prefabs);
    ASSERT_TRUE(again.ok()) << again.status() << "\n" << text;
    ASSERT_EQ(*WriteScene(*again->scene), *first) << text;
    // Nothing else changed either.
    ASSERT_EQ(again->scene->size(), loaded->scene->size()) << text;
  }

  // Otherwise the damage is too small or too large to find anything.
  void CheckAccepted(int iterations) const {
    std::cout << accepted_ << " of " << iterations << " files were accepted\n";
    EXPECT_GT(accepted_, iterations / 50);
    EXPECT_LT(accepted_, iterations * 9 / 10);
  }

  ComponentRegistry components_;
  std::mt19937 random_{1};
  Mutator mutator_{random_};
  int accepted_ = 0;
};

TEST_F(SceneFileFuzzTest, SurvivesDamagedFiles) {
  Scene scene(components_);
  const Entity a = scene.Create("a");
  const Entity b = scene.Create("b", a);
  const Entity c = scene.Create("c", b);
  scene.Edit<Name>(a, [](Name& name) { name.tags = {"x", "y"}; });
  scene.Set<Transform>(b, {.position = {1, 2, 3}, .scale = Vec3(2)});
  scene.Set<Health>(b, {.points = 5, .note = "n"});
  scene.Set<Follow>(c, {.target = scene.Id(a), .others = {scene.Id(b)}});
  scene.Set<Marker>(c, {});
  scene.SetUnknown(a, {{"Warp", {.version = 3, .data = {{"speed", 9}}}}});
  const std::string original = *WriteScene(scene);

  const int iterations = Iterations();
  for (int i = 0; i < iterations && !HasFatalFailure(); ++i) {
    Check(Damage(original, i), nullptr);
  }
  CheckAccepted(iterations);
}

TEST_F(SceneFileFuzzTest, SurvivesDamagedPrefabs) {
  // "outer" contains "inner", and the scene has an instance of "outer" that is
  // changed in every possible way.
  const AssetRef inner = {.id = AssetId::Random(), .path = "inner"};
  const AssetRef outer = {.id = AssetId::Random(), .path = "outer"};
  std::map<AssetId, std::string> files;
  PrefabLibrary prefabs(components_,
                        [&](const AssetRef& asset) -> StatusOr<std::string> {
                          const auto it = files.find(asset.id);
                          if (it != files.end()) return it->second;
                          return Status(StatusCode::kNotFound, "no such file");
                        });

  Scene inner_scene(components_);
  const Entity inner_root = inner_scene.Create("inner");
  const Entity leaf = inner_scene.Create("leaf", inner_root);
  inner_scene.Set<Health>(leaf, {.points = 1});
  inner_scene.Set<Follow>(inner_root, {.target = inner_scene.Id(leaf)});
  files[inner.id] = *WritePrefab(inner_scene);

  Scene outer_scene(components_);
  const Entity outer_root = outer_scene.Create("outer");
  const Entity arm = outer_scene.Create("arm", outer_root);
  outer_scene.Create("hand", arm);
  const Entity nested = *outer_scene.Instantiate(
      *prefabs.Load(inner), inner, EntityId::Random(), "nested", outer_root);
  outer_scene.Set<Follow>(arm, {.target = outer_scene.Id(nested)});
  files[outer.id] = *WritePrefab(outer_scene);

  Scene scene(components_);
  const Entity root = *scene.Instantiate(*prefabs.Load(outer), outer,
                                         EntityId::Random(), "instance");
  const Entity copied_arm = scene.Children(root)[0];
  const Entity copied_nested = scene.Children(root)[1];
  scene.Destroy(scene.Children(copied_arm)[0]);
  scene.Create("added", copied_arm);
  scene.Edit<Name>(copied_arm, [](Name& name) { name.tags = {"changed"}; });
  scene.Remove<Follow>(copied_arm);
  scene.Set<Marker>(copied_nested, {});
  scene.Edit<Health>(scene.Children(copied_nested)[0],
                     [](Health& health) { health.points = 2; });
  const std::string original = *WriteScene(scene);

  const std::map<AssetId, std::string> intact = files;
  const int iterations = Iterations() / 4;
  for (int i = 0; i < iterations && !HasFatalFailure(); ++i) {
    files = intact;
    prefabs.Clear();
    switch (i % 3) {
      case 0:
        Check(Damage(original, i), &prefabs);
        break;
      case 1:
        files[outer.id] = Damage(files[outer.id], i);
        Check(original, &prefabs);
        break;
      default:
        files[inner.id] = Damage(files[inner.id], i);
        Check(Damage(original, i), &prefabs);
    }
  }
  CheckAccepted(iterations);
}

}  // namespace
}  // namespace moengine
