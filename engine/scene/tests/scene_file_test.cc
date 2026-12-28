#include "moengine/scene/scene_file.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <limits>
#include <string>

#include "test_components.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;

constexpr const char* kA = "00000000-0000-4000-8000-00000000000a";
constexpr const char* kB = "00000000-0000-4000-8000-00000000000b";
constexpr const char* kC = "00000000-0000-4000-8000-00000000000c";

class SceneFileTest : public testing::Test {
 protected:
  SceneFileTest() { RegisterTestComponents(components_); }

  // A file with these entities, given as JSON without the outer brackets.
  static std::string File(const std::string& entities,
                          const std::string& more = "") {
    return R"({"format":"moengine.scene","version":1,"entities":[)" + entities +
           "]" + more + "}";
  }
  static std::string EntityText(const std::string& id,
                                const std::string& more) {
    return R"({"id":")" + id + R"(","name":"E")" + more + "}";
  }
  // Not written inside EXPECT_THAT, where MSVC misreads such raw strings.
  static std::string ParentText(const std::string& id) {
    return R"(,"parent":")" + id + "\"";
  }
  std::string ErrorOf(const std::string& text) const {
    return ParseScene(components_, text).status().ToString();
  }
  // Loads and saves.
  std::string Rewrite(const std::string& text) const {
    const StatusOr<LoadedScene> loaded = ParseScene(components_, text);
    if (!loaded.ok()) return loaded.status().ToString();
    const StatusOr<std::string> written = WriteScene(*loaded->scene);
    return written.ok() ? *written : written.status().ToString();
  }

  ComponentRegistry components_;
};

TEST_F(SceneFileTest, WritesTheDocumentedFormat) {
  Scene scene(components_);
  const Entity a = *scene.CreateWithId(*EntityId::Parse(kA), "Crate");
  const Entity b = *scene.CreateWithId(*EntityId::Parse(kB), "Lid", a);
  scene.Edit<Name>(a, [](Name& name) { name.tags = {"wood"}; });
  scene.Edit<Transform>(a, [](Transform& t) { t.position = {0, 0.1f, 0}; });
  scene.Set<Health>(b, {.points = 5});
  scene.Set<Marker>(b, {});
  const StatusOr<std::string> text = WriteScene(scene);
  ASSERT_TRUE(text.ok()) << text.status();
  EXPECT_EQ(*text, R"({
  "component_versions": {
    "Health": 2
  },
  "entities": [
    {
      "components": {
        "Transform": {
          "position": [
            0,
            0.1,
            0
          ]
        }
      },
      "id": "00000000-0000-4000-8000-00000000000a",
      "name": "Crate",
      "parent": null,
      "tags": [
        "wood"
      ]
    },
    {
      "components": {
        "Health": {
          "points": 5
        },
        "Marker": {}
      },
      "id": "00000000-0000-4000-8000-00000000000b",
      "name": "Lid",
      "parent": "00000000-0000-4000-8000-00000000000a"
    }
  ],
  "format": "moengine.scene",
  "version": 1
}
)");
  EXPECT_EQ(Rewrite(*text), *text);
}

TEST_F(SceneFileTest, RestoresEverything) {
  Scene scene(components_);
  const Entity a = scene.Create("a");
  const Entity b = scene.Create("b");
  const Entity a1 = scene.Create("a1", a);
  const Entity a2 = scene.Create("a2", a);
  ASSERT_EQ(scene.SetParent(a1, a2), OkStatus());
  scene.Set<Transform>(a1, {.position = {1e-7f, -3.3f, 1e9f},
                            .rotation = QuatFromEulerDegrees({10, 20, 30}),
                            .scale = {1, 0, -2}});
  scene.Set<Follow>(b, {.target = scene.Id(a1),
                        .others = {EntityId(), scene.Id(b)},
                        .distance = 0.7f});
  const StatusOr<std::string> text = WriteScene(scene);
  ASSERT_TRUE(text.ok()) << text.status();

  const StatusOr<LoadedScene> loaded = ParseScene(components_, *text);
  ASSERT_TRUE(loaded.ok()) << loaded.status();
  EXPECT_THAT(loaded->warnings, IsEmpty());
  const Scene& copy = *loaded->scene;
  std::vector<std::string> names;
  for (const Entity entity : copy.InOrder()) {
    names.push_back(copy.TryGet<Name>(entity)->name);
  }
  EXPECT_THAT(names, ElementsAre("a", "a2", "a1", "b"));
  const Entity copy_a1 = *copy.FindById(scene.Id(a1));
  EXPECT_EQ(*copy.TryGet<Transform>(copy_a1), *scene.TryGet<Transform>(a1));
  EXPECT_EQ(copy.WorldMatrix(copy_a1), scene.WorldMatrix(a1));
  const Follow& follow = *copy.TryGet<Follow>(*copy.FindById(scene.Id(b)));
  EXPECT_EQ(follow.target, scene.Id(a1));
  EXPECT_THAT(follow.others, ElementsAre(EntityId(), scene.Id(b)));
  EXPECT_EQ(follow.distance, 0.7f);
  EXPECT_EQ(*WriteScene(copy), *text);
}

TEST_F(SceneFileTest, AcceptsParentsAfterChildren) {
  const std::string text =
      File(EntityText(kC, ParentText(kB)) + "," +
           EntityText(kB, ParentText(kA)) + "," + EntityText(kA, ""));
  const StatusOr<LoadedScene> loaded = ParseScene(components_, text);
  ASSERT_TRUE(loaded.ok()) << loaded.status();
  std::vector<std::string> ids;
  for (const Entity entity : loaded->scene->InOrder()) {
    ids.push_back(loaded->scene->Id(entity).ToString());
  }
  EXPECT_THAT(ids, ElementsAre(kA, kB, kC));
}

TEST_F(SceneFileTest, LoadsVeryDeepHierarchiesQuickly) {
  Scene scene(components_);
  Entity deepest = kNullEntity;
  for (int i = 0; i < 20'000; ++i) deepest = scene.Create("", deepest);
  const StatusOr<std::string> text = WriteScene(scene);
  ASSERT_TRUE(text.ok()) << text.status();
  EXPECT_EQ(Rewrite(*text), *text);
}

TEST_F(SceneFileTest, UpgradesOldComponents) {
  const std::string old =
      File(EntityText(kA, R"(,"components":{"Health":{"hp":7}})"));
  const StatusOr<LoadedScene> loaded = ParseScene(components_, old);
  ASSERT_TRUE(loaded.ok()) << loaded.status();
  const Scene& scene = *loaded->scene;
  EXPECT_EQ(scene.TryGet<Health>(scene.Roots()[0])->points, 7);
  EXPECT_THAT(Rewrite(old), HasSubstr("\"Health\": 2"));
}

TEST_F(SceneFileTest, KeepsUnknownComponents) {
  const std::string text =
      File(EntityText(kA, R"(,"components":{"Helth":{"x":[1,{"y":null}]}})") +
               "," + EntityText(kB, R"(,"components":{"Helth":3,"Warp":{}})"),
           R"(,"component_versions":{"Helth":4})");
  const StatusOr<LoadedScene> loaded = ParseScene(components_, text);
  ASSERT_TRUE(loaded.ok()) << loaded.status();
  EXPECT_THAT(loaded->warnings,
              ElementsAre("kept, but without effect: unknown component "
                          "\"Helth\"; did you mean \"Health\"?",
                          "kept, but without effect: unknown component "
                          "\"Warp\""));
  const StatusOr<Json> before = ParseJson(text);
  const StatusOr<Json> after = ParseJson(Rewrite(text));
  ASSERT_TRUE(after.ok()) << after.status();
  EXPECT_EQ((*after)["component_versions"], (*before)["component_versions"]);
  for (size_t i = 0; i < 2; ++i) {
    EXPECT_EQ((*after)["entities"][i]["components"],
              (*before)["entities"][i]["components"]);
  }
}

TEST_F(SceneFileTest, RefusesMixedVersionsOfAnUnknownComponent) {
  Scene scene(components_);
  scene.SetUnknown(scene.Create("a"), {{"Warp", {.version = 1, .data = {}}}});
  scene.SetUnknown(scene.Create("b"), {{"Warp", {.version = 2, .data = {}}}});
  EXPECT_EQ(WriteScene(scene).status().code(), StatusCode::kFailedPrecondition);
}

TEST_F(SceneFileTest, WarnsAboutMissingReferences) {
  Scene scene(components_);
  const Entity a = scene.Create("a");
  const Entity b = scene.Create("b");
  const std::string id = scene.Id(b).ToString();
  scene.Set<Follow>(a, {.target = scene.Id(b)});
  scene.Destroy(b);
  const StatusOr<LoadedScene> loaded =
      ParseScene(components_, *WriteScene(scene));
  ASSERT_TRUE(loaded.ok()) << loaded.status();
  EXPECT_THAT(loaded->warnings,
              ElementsAre("\"a\": Follow: no entity has ID " + id));
}

TEST_F(SceneFileTest, ReportsValuesThatCannotBeStored) {
  Scene scene(components_);
  scene.Set<Follow>(scene.Create("a"),
                    {.distance = std::numeric_limits<float>::quiet_NaN()});
  EXPECT_EQ(WriteScene(scene).status().message(),
            "\"a\": Follow.distance: is not a finite number");
}

TEST_F(SceneFileTest, RefusesBadFiles) {
  EXPECT_THAT(ErrorOf(""), HasSubstr("invalid_argument"));
  EXPECT_THAT(ErrorOf("[]"), HasSubstr("not a scene"));
  EXPECT_THAT(ErrorOf(R"({"format":"other","version":1,"entities":[]})"),
              HasSubstr("not a scene, but other"));
  EXPECT_THAT(ErrorOf(R"({"format":"moengine.scene","entities":[]})"),
              HasSubstr("\"version\" is missing"));
  for (const char* const version : {"0", "-1", "1.0", "\"1\"", "3000000000"}) {
    EXPECT_THAT(ErrorOf(R"({"format":"moengine.scene","version":)" +
                        std::string(version) + "}"),
                HasSubstr("a whole number from 1"))
        << version;
  }
  EXPECT_THAT(ErrorOf(R"({"format":"moengine.scene","version":2,"new":[]})"),
              HasSubstr("failed_precondition: saved by a newer engine"));
  EXPECT_THAT(ErrorOf(File("", R"(,"extra":1)")),
              HasSubstr("unknown key \"extra\""));
  EXPECT_THAT(ErrorOf(R"({"format":"moengine.scene","version":1})"),
              HasSubstr("\"entities\" must be a list"));
  EXPECT_THAT(ErrorOf(File("", R"(,"component_versions":{"Health":0})")),
              HasSubstr("Health: a version must"));
}

TEST_F(SceneFileTest, RefusesBadEntities) {
  const std::string a = kA;
  EXPECT_THAT(ErrorOf(File("3")), HasSubstr("entities[0]: must be an object"));
  EXPECT_THAT(ErrorOf(File(R"({"name":"E"})")),
              HasSubstr("entities[0] \"E\": \"id\" must be a string"));
  EXPECT_THAT(ErrorOf(File(EntityText("nope", ""))),
              HasSubstr("entities[0] \"E\": "));
  EXPECT_THAT(
      ErrorOf(File(EntityText("00000000-0000-0000-0000-000000000000", ""))),
      HasSubstr("needs an ID"));
  EXPECT_THAT(ErrorOf(File(EntityText(a, "") + "," + EntityText(a, ""))),
              HasSubstr("entities[1] \"E\": repeats the ID " + a));
  EXPECT_THAT(ErrorOf(File(EntityText(a, R"(,"parnet":null)"))),
              HasSubstr("unknown key \"parnet\""));
  EXPECT_THAT(ErrorOf(File(EntityText(a, R"(,"tags":["x",1])"))),
              HasSubstr("Name.tags[1]: expected a string"));
  EXPECT_THAT(ErrorOf(File(EntityText(a, ParentText(kB)))),
              HasSubstr("there is no parent " + std::string(kB)));
  EXPECT_THAT(ErrorOf(File(EntityText(a, ParentText(a)))),
              HasSubstr("is part of a cycle"));
}

TEST_F(SceneFileTest, RefusesBadComponents) {
  const auto error = [&](const std::string& components,
                         const std::string& more = "") {
    return ErrorOf(File(EntityText(kA, ",\"components\":" + components), more));
  };
  EXPECT_THAT(error("[]"), HasSubstr("\"components\" must be an object"));
  EXPECT_THAT(error(R"({"Name":{"name":"x"}})"),
              HasSubstr("instead of a Name"));
  EXPECT_THAT(error(R"({"Transform":{"position":[1,2]}})"),
              HasSubstr("entities[0] \"E\": Transform.position: expected a "
                        "list of 3 numbers"));
  EXPECT_THAT(error(R"({"Health":3})"), HasSubstr("expected an object"));
  EXPECT_THAT(
      error(R"({"Health":{}})", R"(,"component_versions":{"Health":3})"),
      HasSubstr("saved by a newer engine"));
  EXPECT_THAT(error(R"({"Marker":{"x":1}})"), HasSubstr("unknown field \"x\""));
}

}  // namespace
}  // namespace moengine
