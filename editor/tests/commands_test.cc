#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "moengine/core/file_system.h"
#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/editor/command_registry.h"
#include "moengine/editor/editor_session.h"
#include "moengine/editor/scene_commands.h"
#include "moengine/reflect/json_schema.h"
#include "moengine/reflect/references.h"
#include "moengine/runtime/game.h"
#include "moengine/scene/component_registry.h"
#include "moengine/scene/prefab.h"
#include "moengine/scene/scene.h"
#include "moengine/scene/scene_file.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;

Json Nothing() { return Json::object(); }

class CommandsTest : public testing::Test {
 protected:
  CommandsTest() {
    RegisterEngineComponents(components_);
    RegisterSceneCommands(registry_);
    RegisterEditCommands(registry_);

    Scene source(components_);
    const Entity root = source.Create("robot");
    source.Create("arm", root);
    prefab_text_ = *WritePrefab(source);
    session_ = std::make_unique<EditorSession>(EditorSession::Options{
        .files = *FileSystem::Open(directory_.path()),
        .components = &components_,
        .read_prefab = [this](const AssetRef& asset) -> StatusOr<std::string> {
          if (asset.id == robot_) return prefab_text_;
          return Status(StatusCode::kNotFound, "no such prefab");
        },
        .refresh_assets = [this] { return refresh_(); }});
  }

  Json Run(std::string_view command, const Json& parameters = Nothing()) {
    StatusOr<Json> result =
        registry_.Run(*session_, command, parameters, "test");
    EXPECT_EQ(result.status(), OkStatus()) << command << parameters;
    return result.ok() ? *std::move(result) : Json::object();
  }

  // Also checks that nothing has changed.
  Status Fail(std::string_view command, const Json& parameters = Nothing()) {
    const std::string scene = Text();
    const size_t steps = session_->undo_steps().size();
    const StatusOr<Json> result =
        registry_.Run(*session_, command, parameters, "test");
    EXPECT_FALSE(result.ok()) << command << parameters;
    EXPECT_EQ(Text(), scene) << command << parameters;
    EXPECT_EQ(session_->undo_steps().size(), steps);
    return result.status();
  }

  std::string Create(std::string_view name, const Json& parent = nullptr) {
    return Run("entity.create", {{"name", name}, {"parent", parent}})["entity"];
  }

  // A scene with an instance of a prefab.
  std::string OpenSceneWithRobot() {
    Scene scene(components_);
    PrefabLibrary library(components_, [this](const AssetRef&) {
      return StatusOr<std::string>(prefab_text_);
    });
    const AssetRef asset = {.id = robot_, .path = "robot"};
    const Entity robot = *scene.Instantiate(*library.Load(asset), asset,
                                            EntityId::Random(), "guard");
    WriteRaw(directory_.path() / "robot.scene.json", *WriteScene(scene));
    Run("scene.open",
        {{"path", "robot.scene.json"}, {"discard_changes", true}});
    return scene.Id(robot).ToString();
  }

  std::string Text() const { return *WriteScene(session_->scene()); }

  std::vector<std::string> Names(const Json& list) const {
    std::vector<std::string> names;
    for (const Json& entity : list["entities"]) names.push_back(entity["name"]);
    return names;
  }

  TempDir directory_;
  ComponentRegistry components_;
  CommandRegistry registry_;
  std::string prefab_text_;
  std::function<Status()> refresh_ = [] { return OkStatus(); };
  const AssetId robot_ = AssetId::Random();
  std::unique_ptr<EditorSession> session_;
};

// ---- The registry --------------------------------------------------------

TEST_F(CommandsTest, AllCommandsAreDescribed) {
  for (const auto& [name, command] : registry_.commands()) {
    EXPECT_EQ(std::count(name.begin(), name.end(), '.'), 1) << name;
    EXPECT_EQ(name.find_first_not_of("abcdefghijklmnopqrstuvwxyz_."),
              std::string::npos)
        << name;
    EXPECT_EQ(command.doc.back(), '.') << name;
    EXPECT_EQ(JsonSchema(*command.parameters)["type"], "object") << name;
  }
}

TEST_F(CommandsTest, MistakesAreExplained) {
  EXPECT_EQ(Fail("entity.creat").message(),
            "unknown command \"entity.creat\"; did you mean "
            "\"entity.create\"?");
  EXPECT_THAT(Fail("entity.create", {{"nam", "x"}}).message(),
              HasSubstr("did you mean \"name\"?"));
  EXPECT_THAT(Fail("entity.delete").message(),
              HasSubstr("\"entity\" is missing"));
  EXPECT_EQ(Fail("entity.create", Json::array()).code(),
            StatusCode::kInvalidArgument);

  const std::string lamp = Create("lamp");
  Run("component.add", {{"entity", lamp}, {"component", "PointLight"}});
  EXPECT_EQ(Fail("component.set", {{"entity", lamp},
                                   {"component", "PointLight"},
                                   {"fields", {{"colour", {1, 0, 0}}}}})
                .message(),
            "PointLight: unknown field \"colour\"; did you mean \"color\"?");
  EXPECT_THAT(
      Fail("component.set", {{"entity", lamp}, {"component", "PointLihgt"}})
          .message(),
      HasSubstr("did you mean \"PointLight\"?"));
  EXPECT_THAT(Fail("component.set", {{"entity", EntityId::Random().ToString()},
                                     {"component", "PointLight"}})
                  .message(),
              HasSubstr("no entity has ID"));
}

// ---- Entities and components ---------------------------------------------

TEST_F(CommandsTest, CreatesAnEntityWithEverything) {
  const std::string parent = Create("house");
  Create("door", parent);
  const std::string id = EntityId::Random().ToString();
  EXPECT_EQ(
      Run("entity.create",
          {{"name", "lamp"},
           {"parent", parent},
           {"index", 0},
           {"id", id},
           {"tags", {"light"}},
           {"components",
            {{"Transform", {{"position", {1, 2, 3}}, {"rotation", {0, 90, 0}}}},
             {"PointLight", {{"intensity", 7}}}}}})["entity"],
      id);
  const Json lamp = Run("entity.get", {{"entity", id}});
  EXPECT_EQ(lamp["name"], "lamp");
  EXPECT_EQ(lamp["tags"], Json({"light"}));
  EXPECT_EQ(lamp["parent"], parent);
  EXPECT_EQ(lamp["components"]["PointLight"]["intensity"], 7);
  EXPECT_EQ(lamp["components"]["Transform"]["position"], Json({1, 2, 3}));
  EXPECT_NEAR(lamp["rotation_degrees"][1].get<double>(), 90, 1e-3);
  EXPECT_EQ(lamp["world_position"], Json({1, 2, 3}));
  EXPECT_EQ(lamp["prefab"], nullptr);
  EXPECT_EQ(Run("entity.get", {{"entity", parent}})["children"][0], id);

  EXPECT_EQ(Fail("entity.create", {{"id", id}}).code(),
            StatusCode::kAlreadyExists);
  // The second component is wrong, so the first is not added either.
  EXPECT_THAT(
      Fail("entity.create",
           {{"components",
             {{"Camera", Nothing()}, {"PointLight", {{"intensity", -1}}}}}})
          .message(),
      HasSubstr("PointLight.intensity: must be from"));
  EXPECT_THAT(
      Fail("entity.create", {{"components", {{"Name", Nothing()}}}}).message(),
      HasSubstr("use entity.update"));
  EXPECT_FALSE(
      Fail("entity.create",
           {{"components", {{"Transform", {{"rotation", {1e300, 0, 0}}}}}}})
          .ok());
}

TEST_F(CommandsTest, UpdatesAnEntity) {
  const std::string id = Create("a");
  Run("component.add", {{"entity", id}, {"component", "Camera"}});
  Run("entity.update", {{"entity", id},
                        {"name", "b"},
                        {"tags", {"x", "y"}},
                        {"components", {{"PointLight", {{"range", 4}}}}},
                        {"remove_components", {"Camera"}}});
  Json entity = Run("entity.get", {{"entity", id}});
  EXPECT_EQ(entity["name"], "b");
  EXPECT_EQ(entity["tags"], Json({"x", "y"}));
  EXPECT_EQ(entity["components"]["PointLight"]["range"], 4);
  EXPECT_FALSE(entity["components"].contains("Camera"));

  // What is not mentioned stays.
  Run("entity.update",
      {{"entity", id}, {"components", {{"PointLight", {{"intensity", 2}}}}}});
  entity = Run("entity.get", {{"entity", id}});
  EXPECT_EQ(entity["name"], "b");
  EXPECT_EQ(entity["tags"], Json({"x", "y"}));
  EXPECT_EQ(entity["components"]["PointLight"]["range"], 4);

  EXPECT_THAT(Fail("entity.update", {{"entity", id},
                                     {"name", "c"},
                                     {"remove_components", {"Transform"}}})
                  .message(),
              HasSubstr("every entity needs"));
}

TEST_F(CommandsTest, NoticesChangesBySomeoneElse) {
  const std::string id = Create("a");
  const int revision = Run("entity.get", {{"entity", id}})["revision"];
  const int next =
      Run("component.add", {{"entity", id},
                            {"component", "Camera"},
                            {"expected_revision", revision}})["revision"];
  EXPECT_NE(next, revision);
  for (const char* const command :
       {"component.set", "component.remove", "component.add"}) {
    EXPECT_THAT(Fail(command, {{"entity", id},
                               {"component", "Camera"},
                               {"expected_revision", revision}})
                    .message(),
                HasSubstr("changed in the meantime"));
  }
  EXPECT_EQ(
      Fail("entity.update", {{"entity", id}, {"expected_revision", revision}})
          .code(),
      StatusCode::kFailedPrecondition);
  // Taking it back is a change as well.
  Run("edit.undo");
  const int undone = Run("entity.get", {{"entity", id}})["revision"];
  EXPECT_NE(undone, revision);
  EXPECT_NE(undone, next);
  // Other entities do not matter.
  Create("b");
  EXPECT_EQ(Run("entity.get", {{"entity", id}})["revision"], undone);
}

TEST_F(CommandsTest, MovesEntities) {
  const std::string a = Create("a");
  const std::string b = Create("b");
  Run("component.set", {{"entity", a},
                        {"component", "Transform"},
                        {"fields", {{"position", {5, 0, 0}}}}});
  Run("entity.reparent", {{"entity", b}, {"parent", a}});
  EXPECT_EQ(Run("entity.get", {{"entity", b}})["world_position"],
            Json({0, 0, 0}));
  Run("entity.reparent", {{"entity", b}, {"index", 0}});
  EXPECT_THAT(Names(Run("scene.tree")), ElementsAre("b", "a"));
  Run("entity.reparent",
      {{"entity", b}, {"parent", a}, {"keep_world_transform", false}});
  EXPECT_EQ(Run("entity.get", {{"entity", b}})["world_position"],
            Json({5, 0, 0}));
  EXPECT_THAT(Fail("entity.reparent", {{"entity", a}, {"parent", b}}).message(),
              HasSubstr("below itself"));
  EXPECT_FALSE(Fail("entity.reparent", {{"entity", a}, {"index", -1}}).ok());
}

TEST_F(CommandsTest, DuplicatesAndDeletes) {
  const std::string a = Create("a");
  Create("child", a);
  Create("last");
  const std::string copy =
      Run("entity.duplicate", {{"entity", a}, {"name", "copy"}})["entity"];
  EXPECT_THAT(Names(Run("scene.tree")),
              ElementsAre("a", "child", "copy", "child", "last"));
  EXPECT_EQ(Run("entity.delete", {{"entity", copy}})["count"], 2);
  EXPECT_THAT(Names(Run("scene.tree")), ElementsAre("a", "child", "last"));
}

TEST_F(CommandsTest, DescribesPrefabs) {
  const std::string robot = OpenSceneWithRobot();
  Json entity = Run("entity.get", {{"entity", robot}});
  EXPECT_EQ(entity["prefab"]["path"], "robot");
  EXPECT_EQ(entity["is_prefab_part"], false);
  const std::string arm = entity["children"][0];
  entity = Run("entity.get", {{"entity", arm}});
  EXPECT_EQ(entity["prefab"], nullptr);
  EXPECT_EQ(entity["is_prefab_part"], true);
  EXPECT_THAT(Fail("entity.reparent", {{"entity", arm}}).message(),
              HasSubstr("unpack"));
}

TEST_F(CommandsTest, ListsInPages) {
  const std::string root = Create("root");
  for (int i = 0; i < 4; ++i) Create("Item " + std::to_string(i), root);
  Json page = Run("scene.tree", {{"limit", 2}});
  EXPECT_THAT(Names(page), ElementsAre("root", "Item 0"));
  EXPECT_EQ(page["total"], 5);
  EXPECT_EQ(page["next_offset"], 2);
  page = Run("scene.tree", {{"limit", 2}, {"offset", 4}});
  EXPECT_THAT(Names(page), ElementsAre("Item 3"));
  EXPECT_EQ(page["next_offset"], nullptr);
  EXPECT_EQ(Run("scene.tree", {{"limit", 5}})["next_offset"], nullptr);
  EXPECT_THAT(Names(Run("scene.tree", {{"offset", 9}})), IsEmpty());

  EXPECT_THAT(Names(Run("scene.tree", {{"max_depth", 0}})),
              ElementsAre("root"));
  page = Run("scene.tree", {{"root", root}, {"max_depth", 1}});
  EXPECT_EQ(page["total"], 5);
  EXPECT_EQ(page["entities"][0]["child_count"], 4);
  EXPECT_EQ(page["entities"][1]["depth"], 1);
  EXPECT_EQ(page["entities"][1]["parent"], root);
  EXPECT_FALSE(Fail("scene.tree", {{"limit", 0}}).ok());
}

TEST_F(CommandsTest, FindsEntities) {
  Run("entity.create", {{"name", "Red Lamp"},
                        {"tags", {"light", "red"}},
                        {"components", {{"PointLight", Nothing()}}}});
  Run("entity.create", {{"name", "Blue lamp"}, {"tags", {"light"}}});
  Run("entity.create", {{"name", "Camera"}});
  EXPECT_THAT(Names(Run("scene.query", {{"name", "LAMP"}})),
              ElementsAre("Red Lamp", "Blue lamp"));
  EXPECT_THAT(Names(Run("scene.query", {{"tag", "red"}})),
              ElementsAre("Red Lamp"));
  EXPECT_THAT(Names(Run("scene.query", {{"component", "PointLight"}})),
              ElementsAre("Red Lamp"));
  EXPECT_THAT(Names(Run("scene.query", {{"name", "blue"}, {"tag", "red"}})),
              IsEmpty());
  EXPECT_FALSE(Fail("scene.query", {{"component", "Lamp"}}).ok());
}

// ---- History --------------------------------------------------------------

TEST_F(CommandsTest, UndoesAndRedoes) {
  EXPECT_EQ(Fail("edit.undo").message(), "there is nothing to undo");
  EXPECT_EQ(Fail("edit.redo").message(), "there is nothing to redo");
  const std::string a = Create("a");
  Create("b");
  Json history = Run("edit.history");
  EXPECT_EQ(history["undo"].size(), 2u);
  EXPECT_EQ(history["undo"][0]["author"], "test");

  EXPECT_EQ(Run("edit.undo")["command"], "entity.create");
  EXPECT_THAT(Names(Run("scene.tree")), ElementsAre("a"));
  Run("edit.redo");
  EXPECT_THAT(Names(Run("scene.tree")), ElementsAre("a", "b"));
  Run("edit.undo");
  Run("entity.delete", {{"entity", a}});  // Drops what could be redone.
  EXPECT_EQ(Fail("edit.redo").code(), StatusCode::kFailedPrecondition);
  history = Run("edit.history", {{"limit", 1}});
  EXPECT_EQ(history["undo"],
            Json::array({{{"command", "entity.delete"}, {"author", "test"}}}));
  EXPECT_EQ(history["redo"], Json::array());
}

TEST_F(CommandsTest, KeepsALimitedHistory) {
  const std::string a = Create("a");
  Run("scene.save", {{"path", "a.scene.json"}});
  for (size_t i = 0; i < EditorSession::kMaxHistory; ++i) {
    Run("entity.update", {{"entity", a}, {"name", std::to_string(i)}});
  }
  EXPECT_EQ(session_->undo_steps().size(), EditorSession::kMaxHistory);
  EXPECT_TRUE(session_->is_modified());
  while (!session_->undo_steps().empty()) Run("edit.undo");
  EXPECT_FALSE(session_->is_modified());
  EXPECT_EQ(Run("entity.get", {{"entity", a}})["name"], "a");
}

TEST_F(CommandsTest, RunsBatches) {
  const Json batch = {
      {"commands",
       {{{"command", "entity.create"}, {"params", {{"name", "table"}}}},
        {{"command", "entity.create"},
         {"params",
          {{"name", "cup"},
           {"parent", {{"$result", 0}, {"field", "entity"}}}}}},
        {{"command", "scene.tree"}}}}};
  const Json results = Run("edit.batch", batch)["results"];
  ASSERT_EQ(results.size(), 3u);
  EXPECT_THAT(Names(results[2]), ElementsAre("table", "cup"));
  EXPECT_EQ(results[2]["entities"][1]["parent"], results[0]["entity"]);

  // One step of the history.
  EXPECT_EQ(Run("edit.undo")["command"], "edit.batch");
  EXPECT_EQ(session_->scene().size(), 0u);
  Run("edit.redo");
  EXPECT_THAT(Names(Run("scene.tree")), ElementsAre("table", "cup"));
}

TEST_F(CommandsTest, ABatchDoesAllOrNothing) {
  const Json create = {{"command", "entity.create"}};
  const auto fail = [&](const Json& second) {
    return Fail("edit.batch", {{"commands", {create, second}}}).message();
  };
  EXPECT_THAT(fail({{"command", "entity.delete"},
                    {"params", {{"entity", EntityId::Random().ToString()}}}}),
              HasSubstr("commands[1] entity.delete: no entity has ID"));
  EXPECT_THAT(fail({{"command", "scene.save"}}),
              HasSubstr("not allowed in a batch"));
  EXPECT_THAT(fail({{"command", "edit.batch"},
                    {"params", {{"commands", Json::array()}}}}),
              HasSubstr("not allowed in a batch"));
  EXPECT_THAT(fail({{"command", "edit.undo"}}),
              HasSubstr("not allowed in a batch"));
  EXPECT_THAT(fail({{"params", Nothing()}}),
              HasSubstr("\"command\" is missing"));
  const auto refer = [&](const Json& reference) {
    return fail(
        {{"command", "entity.delete"}, {"params", {{"entity", reference}}}});
  };
  EXPECT_THAT(refer({{"$result", 1}, {"field", "entity"}}),
              HasSubstr("an earlier command"));
  EXPECT_THAT(refer({{"$result", 0}, {"field", "id"}}),
              HasSubstr("has no field \"id\""));
  EXPECT_THAT(refer({{"$result", -1}, {"field", "entity"}}),
              HasSubstr("expected {"));
  EXPECT_THAT(refer({{"$result", 0}}), HasSubstr("expected {"));
}

// Runs random commands, takes all of them back and repeats them. Text() has
// everything about a scene.
TEST_F(CommandsTest, EveryEditCanBeUndone) {
  OpenSceneWithRobot();
  std::mt19937 random(1);
  const auto pick = [&](size_t count) { return random() % count; };
  const auto any_entity = [&]() -> Json {
    const std::vector<Entity> all = session_->scene().InOrder();
    if (all.empty()) return nullptr;
    return session_->scene().Id(all[pick(all.size())]).ToString();
  };
  const std::vector<std::string> types = {"PointLight", "Camera", "RigidBody",
                                          "BoxCollider"};
  std::set<std::string> succeeded;
  std::vector<std::string> states = {Text()};
  for (int i = 0; states.size() <= 500; ++i) {
    std::vector<std::pair<std::string, Json>> choices;
    const Json entity = any_entity();
    const std::string& type = types[pick(types.size())];
    const Json position = {pick(9), pick(9), pick(9)};
    choices.emplace_back("entity.create",
                         Json{{"name", std::to_string(i)},
                              {"parent", any_entity()},
                              {"index", pick(4)},
                              {"components", {{type, Nothing()}}}});
    choices.emplace_back("entity.duplicate", Json{{"entity", entity}});
    choices.emplace_back("entity.delete", Json{{"entity", entity}});
    choices.emplace_back(
        "entity.reparent",
        Json{{"entity", entity}, {"parent", any_entity()}, {"index", pick(4)}});
    choices.emplace_back(
        "entity.update",
        Json{{"entity", entity},
             {"tags", {std::to_string(i)}},
             {"components", {{"Transform", {{"position", position}}}}}});
    choices.emplace_back("component.add",
                         Json{{"entity", entity}, {"component", type}});
    choices.emplace_back("component.remove",
                         Json{{"entity", entity}, {"component", type}});
    choices.emplace_back("component.set",
                         Json{{"entity", entity},
                              {"component", "Transform"},
                              {"fields", {{"position", position}}}});
    const auto [command, parameters] = choices[pick(choices.size())];
    choices.erase(choices.begin() + 1);  // Duplicates grow without limit.
    Json steps = Json::array();
    for (int k = 0; k < 2; ++k) {
      const auto& [name, params] = choices[pick(choices.size())];
      steps.push_back({{"command", name}, {"params", params}});
    }
    const bool is_batch = pick(8) == 0;
    if (command == "entity.duplicate" && session_->scene().size() > 100) {
      continue;
    }
    const std::string name = is_batch ? "edit.batch" : command;
    const StatusOr<Json> result = registry_.Run(
        *session_, name, is_batch ? Json{{"commands", steps}} : parameters,
        "test");
    if (!result.ok()) {
      ASSERT_EQ(Text(), states.back()) << name << result.status();
      continue;
    }
    succeeded.insert(name);
    states.push_back(Text());
  }
  for (const auto& [name, command] : registry_.commands()) {
    if (command.kind == CommandKind::kEdit) {
      EXPECT_TRUE(succeeded.contains(name)) << "add " << name << " to the test";
    }
  }
  ASSERT_EQ(session_->undo_steps().size(), states.size() - 1);
  for (size_t i = states.size() - 1; i-- > 0;) {
    Run("edit.undo");
    ASSERT_EQ(Text(), states[i]) << i;
  }
  for (size_t i = 1; i < states.size(); ++i) {
    Run("edit.redo");
    ASSERT_EQ(Text(), states[i]) << i;
  }
}

TEST_F(CommandsTest, OpeningASceneReadsPrefabsAgain) {
  OpenSceneWithRobot();
  EXPECT_THAT(Names(Run("scene.tree")), ElementsAre("guard", "arm"));
  Scene source(components_);
  const Entity root = source.Create("robot");
  source.Create("leg", root);
  prefab_text_ = *WritePrefab(source);
  Run("scene.open", {{"path", "robot.scene.json"}});
  EXPECT_THAT(Names(Run("scene.tree")), ElementsAre("guard", "leg"));
}

TEST_F(CommandsTest, OpeningASceneRefreshesAssetsFirst) {
  OpenSceneWithRobot();
  Scene source(components_);
  source.Create("new robot");
  refresh_ = [&] {
    prefab_text_ = *WritePrefab(source);
    return OkStatus();
  };
  Run("scene.open", {{"path", "robot.scene.json"}});
  EXPECT_THAT(Names(Run("scene.tree")), ElementsAre("guard"));

  refresh_ = [] { return Status(StatusCode::kUnavailable, "disk is gone"); };
  EXPECT_THAT(Fail("scene.open", {{"path", "robot.scene.json"}}).message(),
              HasSubstr("disk is gone"));
  EXPECT_THAT(Names(Run("scene.tree")), ElementsAre("guard"));
}

// ---- Scene files ----------------------------------------------------------

TEST_F(CommandsTest, CreatesSavesAndOpensScenes) {
  EXPECT_THAT(Fail("scene.save").message(), HasSubstr("has no file yet"));
  Run("scene.create", {{"path", "scenes/a.scene.json"}});
  const std::string id = Create("a");
  Json state = Run("scene.state");
  EXPECT_EQ(state["path"], "scenes/a.scene.json");
  EXPECT_EQ(state["is_modified"], true);
  EXPECT_EQ(state["entity_count"], 1);
  EXPECT_THAT(Fail("scene.create", {{"path", "b.scene.json"}}).message(),
              HasSubstr("not saved"));
  EXPECT_THAT(Fail("scene.open", {{"path", "scenes/a.scene.json"}}).message(),
              HasSubstr("not saved"));
  Run("scene.save");
  EXPECT_EQ(Run("scene.state")["is_modified"], false);
  EXPECT_EQ(ReadRaw(directory_.path() / "scenes" / "a.scene.json"), Text());

  // Saved is a state of the scene, not a moment.
  Run("entity.delete", {{"entity", id}});
  EXPECT_EQ(Run("scene.state")["is_modified"], true);
  Run("edit.undo");
  EXPECT_EQ(Run("scene.state")["is_modified"], false);
  Run("edit.undo");
  EXPECT_EQ(Run("scene.state")["is_modified"], true);

  Run("scene.create", {{"path", "b.scene.json"}, {"discard_changes", true}});
  EXPECT_EQ(session_->scene().size(), 0u);
  EXPECT_EQ(Run("scene.open", {{"path", "scenes/a.scene.json"}}),
            Json({{"path", "scenes/a.scene.json"},
                  {"entity_count", 1},
                  {"warnings", Json::array()}}));
  EXPECT_THAT(session_->undo_steps(), IsEmpty());
}

TEST_F(CommandsTest, DoesNotOverwriteByAccident) {
  Run("scene.create", {{"path", "a.scene.json"}});
  Run("scene.create", {{"path", "b.scene.json"}});
  EXPECT_EQ(Fail("scene.create", {{"path", "a.scene.json"}}).code(),
            StatusCode::kAlreadyExists);
  EXPECT_EQ(Fail("scene.save", {{"path", "a.scene.json"}}).code(),
            StatusCode::kAlreadyExists);
  // The same path, written differently.
  Create("x");
  Run("scene.save", {{"path", "./b.scene.json"}});

  const std::string other = Text() + " ";
  WriteRaw(directory_.path() / "b.scene.json", other);
  EXPECT_THAT(Fail("scene.save").message(),
              HasSubstr("changed by another program"));
  EXPECT_EQ(ReadRaw(directory_.path() / "b.scene.json"), other);
  Run("scene.save", {{"overwrite", true}});
  EXPECT_EQ(ReadRaw(directory_.path() / "b.scene.json"), Text());
  Run("scene.save", {{"path", "a.scene.json"}, {"overwrite", true}});
  EXPECT_EQ(Run("scene.state")["path"], "a.scene.json");
}

TEST_F(CommandsTest, RefusesWrongScenes) {
  for (const char* const path : {"../a.scene.json", "/a.scene.json", "a.json",
                                 ".scene.json", "scenes/.scene.json", ""}) {
    EXPECT_FALSE(Fail("scene.create", {{"path", path}}).ok()) << path;
    EXPECT_FALSE(Fail("scene.open", {{"path", path}}).ok()) << path;
  }
  EXPECT_EQ(Fail("scene.open", {{"path", "none.scene.json"}}).code(),
            StatusCode::kNotFound);
  Create("kept");
  Run("scene.save", {{"path", "good.scene.json"}});
  WriteRaw(directory_.path() / "bad.scene.json", "{}");
  EXPECT_THAT(Fail("scene.open", {{"path", "bad.scene.json"}}).message(),
              HasSubstr("bad.scene.json: "));
  EXPECT_EQ(Run("scene.state")["path"], "good.scene.json");
}

}  // namespace
}  // namespace moengine
