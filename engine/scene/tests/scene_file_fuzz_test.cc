// Feeds damaged scene files to the parser.
//
// Runs a fixed sequence, so that failures can be repeated. Set
// MOENGINE_FUZZ_ITERATIONS for a longer search, best with the asan preset.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#include "moengine/core/json.h"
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
    const std::vector<std::string> keys = {
        "id",       "name",   "parent", "tags",      "components", "Health",
        "Follow",   "Marker", "Warp",   "Transform", "Name",       "points",
        "position", "hp",     "target", "others",    "version",    ""};
    return keys[Below(keys.size())];
  }

  static constexpr const char* kId = "00000000-0000-4000-8000-00000000000a";
  std::mt19937& random_;
};

TEST(SceneFileFuzzTest, SurvivesDamagedFiles) {
  ComponentRegistry components;
  RegisterTestComponents(components);
  Scene scene(components);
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
  const Json original_json = *ParseJson(original);

  std::mt19937 random(1);
  Mutator mutator(random);
  int accepted = 0;
  const int iterations = Iterations();
  for (int i = 0; i < iterations; ++i) {
    std::string text;
    if (i % 4 == 0) {
      text = mutator.DamageText(original);
    } else {
      Json json = original_json;
      mutator.DamageJson(json);
      const StatusOr<std::string> written =
          WriteJson(json, JsonStyle::kCompact);
      ASSERT_TRUE(written.ok()) << written.status();
      text = *written;
    }
    const StatusOr<LoadedScene> loaded = ParseScene(components, text);
    if (!loaded.ok()) {
      ASSERT_FALSE(loaded.status().message().empty()) << text;
      continue;
    }
    ++accepted;
    // Whatever is accepted can be saved, and saving again changes nothing.
    const StatusOr<std::string> first = WriteScene(*loaded->scene);
    ASSERT_TRUE(first.ok()) << first.status() << "\n" << text;
    const StatusOr<LoadedScene> again = ParseScene(components, *first);
    ASSERT_TRUE(again.ok()) << again.status() << "\n" << text;
    ASSERT_EQ(*WriteScene(*again->scene), *first) << text;
  }
  std::cout << accepted << " of " << iterations << " files were accepted\n";
  // Otherwise the damage is too small or too large to find anything.
  EXPECT_GT(accepted, iterations / 50);
  EXPECT_LT(accepted, iterations * 9 / 10);
}

}  // namespace
}  // namespace moengine
