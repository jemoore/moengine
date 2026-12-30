#include "moengine/script/script_runner.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "moengine/core/json.h"
#include "moengine/core/log.h"
#include "moengine/core/math.h"
#include "moengine/physics/physics_world.h"
#include "moengine/reflect/fields.h"
#include "moengine/reflect/references.h"
#include "moengine/scene/component_registry.h"
#include "moengine/scene/components.h"
#include "moengine/scene/prefab.h"
#include "moengine/scene/scene.h"
#include "moengine/script/script_component.h"
#include "moengine/script/script_vm.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;

constexpr float kDelta = 1.0f / 60;

class ScriptRunnerTest : public testing::Test {
 protected:
  ScriptRunnerTest() {
    logger_.AddSink(log_);
    RegisterScriptComponent(components_);
    scene_ = std::make_unique<Scene>(components_);
    ScriptRunner::Options options;
    options.logger = &logger_;
    options.load_script =
        [this](const AssetRef& asset) -> StatusOr<ScriptRunner::Source> {
      ++loads_;
      const auto it = files_.find(asset.path);
      if (it == files_.end()) {
        return Status(StatusCode::kNotFound, "the file is missing");
      }
      return ScriptRunner::Source{.path = asset.path, .text = it->second};
    };
    options.find_asset = [this](std::string_view path) -> StatusOr<AssetRef> {
      const std::string name = std::string(path) + ".lua";
      if (files_.contains(name)) return Asset(name);
      if (path == "tree") return Asset(path);
      return Status(StatusCode::kNotFound, "no asset " + std::string(path));
    };
    options.load_prefab =
        [this](const AssetRef&) -> StatusOr<std::shared_ptr<const Prefab>> {
      return prefab_;
    };
    runner_ = std::make_unique<ScriptRunner>(std::move(options));
    runner_->functions().Add(
        "Test.say", {"text"}, "",
        [this](const ScriptValue& value) { said_.push_back(Text(value)); });
  }

  static std::string Text(const ScriptValue& value) {
    if (const auto* const text = std::get_if<std::string>(&value)) {
      return *text;
    }
    if (const auto* const whole = std::get_if<int64_t>(&value)) {
      return std::to_string(*whole);
    }
    if (const auto* const number = std::get_if<double>(&value)) {
      return std::format("{}", *number);
    }
    return std::string(TypeNameOf(value));
  }

  // Always the same ID for the same path.
  static AssetRef Asset(std::string_view path) {
    std::array<uint8_t, 16> bytes = {1};
    for (size_t i = 0; i < path.size(); ++i) {
      bytes.at(1 + i % 15) =
          static_cast<uint8_t>(bytes.at(1 + i % 15) * 31 + path[i]);
    }
    return {.id = AssetId(Uuid(bytes)), .path = std::string(path)};
  }

  // The file is `body`, with the table of functions called S.
  AssetRef File(const std::string& path, std::string_view body) {
    files_[path] = "local S = {}\n" + std::string(body) + "\nreturn S";
    return Asset(path);
  }

  Entity Add(std::string_view name, const std::vector<AssetRef>& scripts,
             const Json& properties = Json::object(),
             Entity parent = kNullEntity) {
    const Entity entity = scene_->Create(name, parent);
    Script component;
    for (const AssetRef& script : scripts) {
      component.scripts.push_back({.script = script, .properties = properties});
    }
    scene_->Set(entity, std::move(component));
    return entity;
  }

  void Start() { runner_->SetScene(*scene_); }
  void Frame(float delta = kDelta) {
    runner_->Update(delta);
    scene_->ApplyQueuedDestroys();
  }

  std::vector<std::string> Said() { return std::exchange(said_, {}); }
  std::vector<std::string> Errors() const {
    std::vector<std::string> errors;
    for (const LogEntry& entry : log_->Entries()) {
      if (entry.level == LogLevel::kError) errors.push_back(entry.message);
    }
    return errors;
  }

  Logger logger_;
  const std::shared_ptr<MemoryLogSink> log_ =
      std::make_shared<MemoryLogSink>(100);
  ComponentRegistry components_;
  std::unique_ptr<Scene> scene_;
  std::shared_ptr<const Prefab> prefab_;
  std::map<std::string, std::string, std::less<>> files_;
  int loads_ = 0;
  std::vector<std::string> said_;
  std::unique_ptr<ScriptRunner> runner_;
};

// ---- Callbacks -------------------------------------------------------------

TEST_F(ScriptRunnerTest, CallsFunctionsInOrder) {
  const AssetRef script = File("a.lua", R"(
      function S:on_start() Test.say('start ' .. self.entity.name) end
      function S:on_update(dt) Test.say('update ' .. self.entity.name) end
      function S:on_fixed_update(dt) Test.say('fixed ' .. self.entity.name) end
      function S:on_destroy() Test.say('destroy ' .. self.entity.name) end)");
  // Created in another order than that of the hierarchy.
  const Entity parent = Add("parent", {script});
  Add("last", {script});
  const Entity child = Add("child", {script}, Json::object(), parent);
  Start();
  EXPECT_THAT(Said(), IsEmpty());
  runner_->FixedUpdate(kDelta);
  EXPECT_THAT(Said(), ElementsAre("start parent", "start child", "start last",
                                  "fixed parent", "fixed child", "fixed last"));
  Frame();
  EXPECT_THAT(Said(),
              ElementsAre("update parent", "update child", "update last"));
  ASSERT_TRUE(scene_->SetParent(child, kNullEntity).ok());
  Frame();
  EXPECT_THAT(Said(),
              ElementsAre("update parent", "update last", "update child"));
  scene_->QueueDestroy(parent);
  Frame();
  EXPECT_THAT(Said(), ElementsAre("update parent", "update last",
                                  "update child", "destroy parent"));
  Frame();
  EXPECT_THAT(Said(), ElementsAre("update last", "update child"));
  EXPECT_THAT(Errors(), IsEmpty());
}

TEST_F(ScriptRunnerTest, SeveralScriptsOnAnEntity) {
  const AssetRef a = File("a.lua", "function S:on_update() Test.say('a') end");
  const AssetRef b = File("b.lua", "function S:on_update() Test.say('b') end");
  const Entity entity = Add("e", {b, a, b});
  Start();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("b", "a", "b"));
  scene_->Edit<Script>(entity,
                       [](Script& script) { script.scripts.pop_back(); });
  Frame();
  EXPECT_THAT(Said(), ElementsAre("b", "a"));
  scene_->Remove<Script>(entity);
  Frame();
  EXPECT_THAT(Said(), IsEmpty());
}

TEST_F(ScriptRunnerTest, InstancesHaveTheirOwnData) {
  const AssetRef script = File("a.lua", R"(
      function S:on_start() self.count = #self.entity.name end
      function S:on_update(dt)
        self.count = self.count + 1
        Test.say(self.count)
      end)");
  Add("a", {script});
  Add("bbb", {script});
  Start();
  Frame();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("2", "4", "3", "5"));
  EXPECT_EQ(loads_, 1);
}

TEST_F(ScriptRunnerTest, PassesTheTime) {
  Add("a", {File("a.lua", R"(
      function S:on_update(dt) Test.say(dt) end
      function S:on_fixed_update(dt) Test.say(dt * 2) end)")});
  Start();
  runner_->FixedUpdate(0.5f);
  Frame(0.25f);
  EXPECT_THAT(Said(), ElementsAre("1", "0.25"));
}

TEST_F(ScriptRunnerTest, EntitiesOfScriptsStartInTheNextFrame) {
  // Would never end if it started at once.
  Add("a", {File("a.lua", R"(
      function S:on_start()
        Test.say(self.entity.name)
        local new = Scene.create(self.entity.name .. 'a')
        new:add('Script', { scripts = { { script = 'a' } } })
      end)")});
  Start();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("a"));
  Frame();
  EXPECT_THAT(Said(), ElementsAre("aa"));
}

TEST_F(ScriptRunnerTest, ChildrenAreToldBeforeTheyAreDestroyed) {
  const AssetRef script = File("a.lua", R"(
      function S:on_destroy()
        Test.say(self.entity.name .. ' ' .. tostring(self.entity:is_valid()))
        local other = Scene.find('other')
        if other then other:destroy() end
      end)");
  const Entity parent = Add("parent", {script});
  Add("child", {script}, Json::object(), parent);
  Add("other", {script});
  Add("d", {File("d.lua",
                 "function S:on_update() "
                 "Scene.find('parent'):destroy() "
                 "Scene.find('parent'):destroy() end")});
  Start();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("parent true", "child true", "other true"));
  EXPECT_EQ(scene_->size(), 1);
}

TEST_F(ScriptRunnerTest, OthersCanDestroyEntities) {
  const Entity entity = Add("a", {File("a.lua", R"(
      function S:on_destroy() Test.say(self.entity:is_valid()) end)")});
  Start();
  Frame();
  scene_->Destroy(entity);
  Frame();
  EXPECT_THAT(Said(), ElementsAre("boolean"));
  Frame();
  EXPECT_THAT(Said(), IsEmpty());
}

TEST_F(ScriptRunnerTest, AnotherScene) {
  const AssetRef script = File("a.lua", R"(
      function S:on_start() Test.say('start') end
      function S:on_destroy() Test.say('end ' .. self.entity.name) end)");
  Add("a", {script});
  Start();
  Frame();
  Said();
  const std::unique_ptr<Scene> old = std::move(scene_);
  scene_ = std::make_unique<Scene>(components_);
  Start();
  EXPECT_THAT(Said(), ElementsAre("end a"));
  Add("b", {script});
  Frame();
  EXPECT_THAT(Said(), ElementsAre("start"));
}

// ---- Errors ----------------------------------------------------------------

TEST_F(ScriptRunnerTest, ErrorsStopOnlyOneInstance) {
  const AssetRef script = File("a.lua", R"(
      function S:on_update()
        Test.say(self.entity.name)
        if self.entity.name == 'bad' then error('oh no') end
      end
      function S:on_destroy() Test.say('destroy') end)");
  Add("bad", {script});
  Add("good", {script});
  Start();
  Frame();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("bad", "good", "good"));
  ASSERT_EQ(Errors().size(), 1);
  EXPECT_THAT(Errors()[0], HasSubstr("a.lua:5: oh no"));
  const LogEntry entry = log_->Entries().back();
  EXPECT_EQ(entry.category, "script");
  EXPECT_EQ(entry.fields[0].value, "bad");
  EXPECT_EQ(entry.fields[1].value, "a.lua");
}

struct UnusableFile {
  std::string text;
  std::string message;
};
class UnusableFileTest : public ScriptRunnerTest,
                         public testing::WithParamInterface<UnusableFile> {};

TEST_P(UnusableFileTest, IsReportedOnce) {
  files_["a.lua"] = GetParam().text;
  Add("a", {Asset("a.lua")});
  Add("b", {Asset("a.lua")});
  Start();
  Frame();
  Frame();
  EXPECT_THAT(Errors(), ElementsAre(HasSubstr(GetParam().message)));
}

INSTANTIATE_TEST_SUITE_P(
    All, UnusableFileTest,
    testing::Values(
        UnusableFile{"local x =", "a.lua:1: "},
        UnusableFile{"error('at load')", "at load"},
        UnusableFile{"return 5",
                     "must return a table with its functions, not number"},
        UnusableFile{"return {on_update = 5}", "on_update must be a function"},
        UnusableFile{"return {properties = 5}", "must be a table"},
        UnusableFile{"return {properties = {entity = {type = 'int'}}}",
                     "taken by the engine"},
        UnusableFile{"return {properties = {x = {type = 'bool', min = 1}}}",
                     "only numbers"},
        UnusableFile{"return {properties = {x = {type = 'int', min = 5, "
                     "default = 1}}}",
                     "property x: default: must be at least 5"},
        UnusableFile{"return {properties = {x = {default = 1}}}",
                     "`type` is missing"},
        UnusableFile{"return {properties = {x = {type = 'flaot'}}}",
                     "a.lua: property x: there is no type \"flaot\"; did you "
                     "mean"}));

TEST_F(ScriptRunnerTest, MissingFiles) {
  Add("a", {Asset("none.lua"), AssetRef()});
  Start();
  Frame();
  EXPECT_THAT(Errors(), ElementsAre("the file is missing"));
}

// ---- Properties ------------------------------------------------------------

constexpr std::string_view kProperties = R"(
  S.properties = {
    speed = { type = 'float', default = 90, min = 0, max = 720 },
    count = { type = 'int' },
    title = { type = 'string', default = 'x', doc = 'Its title.' },
    way = { type = 'vec3', default = Vec3.up },
    tint = { type = 'color' },
    on = { type = 'bool', default = true },
    target = { type = 'entity' },
    model = { type = 'asset' },
  }
  function S:on_start()
    Test.say(self.speed) Test.say(self.count) Test.say(self.title)
    Test.say(tostring(self.way)) Test.say(tostring(self.tint))
    Test.say(tostring(self.on))
    Test.say(self.target and self.target.name or 'nil')
    Test.say(self.model or 'nil')
  end)";

TEST_F(ScriptRunnerTest, PropertiesHaveDefaults) {
  Add("a", {File("a.lua", kProperties)});
  Start();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("90", "0", "x", "Vec3(0, 1, 0)",
                                  "Color(1, 1, 1, 1)", "true", "nil", "nil"));
  EXPECT_THAT(Errors(), IsEmpty());
}

TEST_F(ScriptRunnerTest, PropertiesComeFromTheComponent) {
  const Entity other = scene_->Create("other");
  Add("a", {File("a.lua", kProperties)},
      {{"speed", 5},
       {"count", 7},
       {"title", "hi"},
       {"way", {1, 2, 3}},
       {"tint", {1, 0, 0}},
       {"on", false},
       {"target", {{"entity", scene_->Id(other).ToString()}}},
       {"model", {{"asset", AssetRefToJson(Asset("box"))}}}});
  Start();
  Frame();
  EXPECT_THAT(Said(),
              ElementsAre("5", "7", "hi", "Vec3(1, 2, 3)", "Color(1, 0, 0, 1)",
                          "false", "other", "box"));
  EXPECT_THAT(Errors(), IsEmpty());
}

TEST_F(ScriptRunnerTest, WrongPropertiesUseTheDefault) {
  Add("a", {File("a.lua", kProperties)},
      {{"speed", 1000}, {"count", "x"}, {"target", "x"}});
  Start();
  Frame();
  EXPECT_THAT(Said(), testing::Contains("90"));
  ASSERT_EQ(Errors().size(), 3);
  EXPECT_THAT(Errors()[0], HasSubstr("property count: "));
  EXPECT_THAT(Errors()[1], HasSubstr("property speed: must be at most 720"));
  EXPECT_THAT(Errors()[2], HasSubstr("property target: expected null or"));
}

TEST_F(ScriptRunnerTest, ScriptsReadAndWriteScriptComponents) {
  File("a.lua", kProperties);
  Start();
  const StatusOr<ScriptValue> result = runner_->vm().Run(R"(
      local other = Scene.create('other')
      local entity = Scene.create('a')
      entity:add('Script', { scripts = { { script = 'a', properties = {
          speed = 4, way = Vec3(1, 2, 3), tint = Color.red, on = false,
          target = other } } } })
      local properties = entity.Script.scripts[1].properties
      assert(properties.speed == 4 and properties.on == false)
      assert(properties.way[3] == 3 and properties.target == other)
      entity.Script.scripts = {
          { script = 'a', properties = properties } })",
                                                         "test");
  ASSERT_EQ(result.status(), OkStatus());
  Frame();
  EXPECT_THAT(Said(),
              ElementsAre("4", "0", "x", "Vec3(1, 2, 3)", "Color(1, 0, 0, 1)",
                          "false", "other", "nil"));
  EXPECT_THAT(runner_->vm()
                  .Run("Scene.create('b'):add('Script', {scripts = {{"
                       "properties = {x = function() end}}}})",
                       "test")
                  .status()
                  .message(),
              HasSubstr("a function cannot be stored"));
}

TEST_F(ScriptRunnerTest, ScriptsCannotBreakTheEngineWithGlobals) {
  Add("a", {File("a.lua", R"(
      for _, name in ipairs({'setmetatable', 'type', 'error', 'ipairs',
                             'rawget', 'pairs'}) do
        _G[name] = function() return 5 end
      end
      function S:on_start() Test.say(self.entity.name) end)"),
            File("b.lua", R"(
      S.properties = { speed = { type = 'int', default = 7 } }
      function S:on_update() Test.say(self.speed + 1) end
      function S:on_start() Test.say(self.speed) end)")});
  Start();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("a", "7", "8"));
  EXPECT_EQ(runner_->Reload(Asset("b.lua")), OkStatus());
  Frame();
  EXPECT_THAT(Said(), ElementsAre("8"));
  EXPECT_THAT(Errors(), IsEmpty());
}

TEST_F(ScriptRunnerTest, FilesCanUseOtherScriptsWhileTheyLoad) {
  File("late.lua", R"(
      Scene.find('last'):script('counter').count = 10
      Scene.create('new'):add('Script', {scripts = {{script = 'counter'}}})
      Scene.find('new'):script('counter').count = 20)");
  const AssetRef counter = File("counter.lua", R"(
      function S:on_start() self.count = self.count or 0 end
      function S:on_update()
        self.count = self.count + 1
        Test.say(self.entity.name .. ' ' .. self.count)
      end
      function S:on_destroy() Test.say('destroy') end)");
  const Entity first = Add("first", {});
  Add("last", {counter});
  Start();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("last 1"));
  scene_->Set(first, Script{{{.script = Asset("late.lua")}}});
  Frame();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("last 11", "last 12", "new 21"));
  EXPECT_THAT(Errors(), IsEmpty());
}

TEST_F(ScriptRunnerTest, EmptyAndHugeProperties) {
  Start();
  const Entity entity =
      Add("a", {File("a.lua", "")}, {{"big", uint64_t{1} << 63}});
  const StatusOr<ScriptValue> result = runner_->vm().Run(R"(
      local a = Scene.find('a')
      assert(a.Script.scripts[1].properties.big == 2.0 ^ 63)
      a.Script.scripts = { { script = 'a', properties = {} } })",
                                                         "test");
  ASSERT_EQ(result.status(), OkStatus());
  EXPECT_EQ(scene_->TryGet<Script>(entity)->scripts[0].properties,
            Json::object());
}

TEST_F(ScriptRunnerTest, SpawnSetsProperties) {
  auto source = std::make_unique<Scene>(components_);
  const auto prefab = std::make_shared<Prefab>();
  prefab->root = source->Create("Tree");
  source->Set(prefab->root, Script{{{.script = File("a.lua", kProperties)}}});
  prefab->scene = std::move(source);
  prefab_ = prefab;
  Start();
  const auto run = [&](std::string_view options) {
    return runner_->vm()
        .Run("Scene.spawn('tree', {properties = {" + std::string(options) +
                 "}})",
             "test")
        .status();
  };
  ASSERT_TRUE(run("speed = 3, way = Vec3.zero").ok());
  Frame();
  EXPECT_EQ(Said().front(), "3");
  EXPECT_THAT(run("sped = 3").message(), HasSubstr("did you mean \"speed\""));
  EXPECT_THAT(run("speed = 'x'").message(),
              HasSubstr("speed: must be of type"));
  EXPECT_THAT(run("speed = -1").message(), HasSubstr("at least 0"));
  // Mistakes create nothing.
  EXPECT_EQ(scene_->size(), 1);
}

// ---- Other scripts ---------------------------------------------------------

TEST_F(ScriptRunnerTest, ScriptsFindEachOther) {
  const AssetRef door = File("doors/door.lua", R"(
      function S:on_start() Test.say('door starts') end
      function S:open() self.is_open = true end)");
  Add("key", {File("key.lua", R"(
      function S:on_start()
        local door = Scene.find('door'):script('door')
        door:open()
        Test.say(tostring(Scene.find('door'):script('door').is_open))
        Test.say(tostring(self.entity:script('door')))
        Test.say(tostring(self.entity:script('key') == self))
      end)")});
  Add("door", {door});
  Start();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("true", "nil", "true", "door starts"));
}

TEST_F(ScriptRunnerTest, FindsScriptsOfNewEntities) {
  File("b.lua", "function S:on_start() Test.say(self.value) end");
  Add("a", {File("a.lua", R"(
      function S:on_start()
        local new = Scene.create('new')
        new:add('Script', { scripts = { { script = 'b' } } })
        new:script('b').value = 5
      end)")});
  Start();
  Frame();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("5"));
}

TEST_F(ScriptRunnerTest, FindsScriptsThatWereJustAdded) {
  scene_->Create("old");
  File("b.lua", "function S:on_update() Test.say(self.value) end");
  Add("a", {File("a.lua", R"(
      function S:on_start()
        local old = Scene.find('old')
        old:add('Script', { scripts = { { script = 'b' } } })
        old:script('b').value = 5
      end)")});
  Start();
  Frame();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("5"));
}

TEST_F(ScriptRunnerTest, ScriptsShareModules) {
  files_["lib/score.lua"] = "return { value = 1 }";
  const AssetRef script = File("a.lua", R"(
      local score = require('lib.score')
      function S:on_start()
        score.value = score.value + 1
        Test.say(score.value)
      end)");
  Add("a", {script});
  Add("b", {script});
  Start();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("2", "3"));
}

// ---- Timers ----------------------------------------------------------------

TEST_F(ScriptRunnerTest, TimersRunInOrder) {
  Add("a", {File("a.lua", R"(
      function S:on_start()
        Timer.after(0.3, function() Test.say('late') end)
        Timer.after(0.1, function() Test.say('early') end)
        Timer.every(0.2, function() Test.say('again') end)
        local id = Timer.after(0.1, function() Test.say('never') end)
        Timer.cancel(id)
      end)")});
  Start();
  Frame(0.05f);
  EXPECT_THAT(Said(), IsEmpty());
  Frame(0.3f);
  EXPECT_THAT(Said(), ElementsAre("early", "again", "late"));
  Frame(0.05f);
  EXPECT_THAT(Said(), ElementsAre("again"));
  Frame(0.05f);
  EXPECT_THAT(Said(), IsEmpty());
}

TEST_F(ScriptRunnerTest, TimersEndWithTheirScript) {
  const Entity entity = Add("a", {File("a.lua", R"(
      function S:on_start()
        Timer.every(0, function() Test.say('tick') end)
      end)")});
  Start();
  Frame();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("tick", "tick"));
  scene_->QueueDestroy(entity);
  Frame();
  Said();
  Frame();
  EXPECT_THAT(Said(), IsEmpty());
}

TEST_F(ScriptRunnerTest, TimersCanCancelThemselvesAndFail) {
  Add("a", {File("a.lua", R"(
      function S:on_start()
        local id
        id = Timer.every(0, function() Test.say('once') Timer.cancel(id) end)
        Timer.every(0, function() error('broken') end)
      end
      function S:on_update() Test.say('update') end)")});
  Start();
  Frame();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("update", "once", "update"));
  ASSERT_EQ(Errors().size(), 1);
  EXPECT_THAT(Errors()[0], HasSubstr("timer: a.lua:"));
}

TEST_F(ScriptRunnerTest, TimersEndWhenTheirScriptFails) {
  Add("a", {File("a.lua", R"(
      function S:on_start()
        Timer.every(0, function() Test.say('tick') end)
      end
      function S:on_fixed_update() error('x') end)")});
  Start();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("tick"));
  runner_->FixedUpdate(kDelta);
  Frame();
  EXPECT_THAT(Said(), IsEmpty());
}

TEST_F(ScriptRunnerTest, WrongTimes) {
  Start();
  for (const char* const time : {"-1", "0/0", "1/0"}) {
    EXPECT_THAT(
        runner_->vm()
            .Run("Timer.after(" + std::string(time) + ", function() end)",
                 "test")
            .status()
            .message(),
        HasSubstr("the time must"))
        << time;
  }
}

// ---- Contacts --------------------------------------------------------------

constexpr std::string_view kTouch = R"(
  function S:on_collision_enter(contact)
    Test.say('hit ' .. contact.other.name .. ' ' .. tostring(contact.normal)
             .. ' ' .. tostring(contact.point) .. ' ' .. contact.speed)
  end
  function S:on_collision_exit(other) Test.say('left ' .. other.name) end
  function S:on_trigger_enter(other) Test.say('in ' .. other.name) end
  function S:on_trigger_exit(other) Test.say('out ' .. other.name) end)";

ContactEvent Contact(Entity a, Entity b, ContactEvent::Kind kind,
                     bool is_trigger = false) {
  return {.kind = kind,
          .is_trigger = is_trigger,
          .collider_a = a,
          .collider_b = b,
          .body_a = a,
          .body_b = b,
          .point = Vec3(1, 2, 3),
          .normal = Vec3(0, 1, 0),
          .speed = 4};
}

TEST_F(ScriptRunnerTest, DeliversContacts) {
  const AssetRef script = File("a.lua", kTouch);
  const Entity a = Add("a", {script});
  const Entity b = Add("b", {script});
  const Entity plain = scene_->Create("plain");
  Start();
  using Kind = ContactEvent::Kind;
  runner_->DeliverContacts(std::vector{Contact(a, b, Kind::kEnter),
                                       Contact(plain, b, Kind::kEnter)});
  EXPECT_THAT(Said(), ElementsAre("hit b Vec3(0, -1, 0) Vec3(1, 2, 3) 4.0",
                                  "hit a Vec3(0, 1, 0) Vec3(1, 2, 3) 4.0",
                                  "hit plain Vec3(0, 1, 0) Vec3(1, 2, 3) 4.0"));
  runner_->DeliverContacts(std::vector{Contact(a, b, Kind::kExit),
                                       Contact(a, b, Kind::kEnter, true),
                                       Contact(a, b, Kind::kExit, true)});
  EXPECT_THAT(Said(), ElementsAre("left b", "left a", "in b", "in a", "out b",
                                  "out a"));
}

TEST_F(ScriptRunnerTest, BodiesWithSeveralColliders) {
  const AssetRef script = File("a.lua", kTouch);
  const Entity body = Add("body", {script});
  const Entity left = Add("left", {script}, Json::object(), body);
  const Entity right = Add("right", {}, Json::object(), body);
  const Entity floor = scene_->Create("floor");
  Start();
  using Kind = ContactEvent::Kind;
  const auto contact = [&](Entity collider, Kind kind) {
    ContactEvent event = Contact(collider, floor, kind, true);
    event.body_a = body;
    return event;
  };
  runner_->DeliverContacts(
      std::vector{contact(left, Kind::kEnter), contact(right, Kind::kEnter)});
  // The child and the body, but the body only once.
  EXPECT_THAT(Said(), ElementsAre("in floor", "in floor"));
  runner_->DeliverContacts(std::vector{contact(left, Kind::kExit)});
  EXPECT_THAT(Said(), ElementsAre("out floor"));
  runner_->DeliverContacts(std::vector{contact(right, Kind::kExit)});
  EXPECT_THAT(Said(), ElementsAre("out floor"));
}

TEST_F(ScriptRunnerTest, ContactsWithDestroyedEntities) {
  const Entity a = Add("a", {File("a.lua", R"(
      function S:on_trigger_exit(other)
        Test.say(tostring(other:is_valid()))
      end)")});
  const Entity b = scene_->Create("b");
  Start();
  using Kind = ContactEvent::Kind;
  runner_->DeliverContacts(std::vector{Contact(a, b, Kind::kEnter, true)});
  scene_->Destroy(b);
  runner_->DeliverContacts(std::vector{Contact(a, b, Kind::kExit, true)});
  EXPECT_THAT(Said(), ElementsAre("false"));
  EXPECT_THAT(Errors(), IsEmpty());
}

// ---- Reloading -------------------------------------------------------------

TEST_F(ScriptRunnerTest, ReloadKeepsData) {
  const AssetRef script = File("a.lua", R"(
      S.properties = { step = { type = 'int', default = 1 } }
      function S:on_start() self.count = 0 self.step = 3 end
      function S:on_update()
        self.count = self.count + 1 Test.say(self.count)
      end)");
  Add("a", {script});
  Start();
  Frame();
  Frame();
  Said();
  File("a.lua", R"(
      S.properties = { step = { type = 'int', default = 100 },
                       more = { type = 'int', default = 10 } }
      function S:on_start() Test.say('not again') end
      function S:on_update()
        self.count = self.count + self.step + self.more Test.say(self.count)
      end)");
  ASSERT_TRUE(runner_->Reload(script).ok());
  Frame();
  EXPECT_THAT(Said(), ElementsAre("15"));
}

TEST_F(ScriptRunnerTest, ReloadWithAnErrorKeepsTheOldVersion) {
  const AssetRef script =
      File("a.lua", "function S:on_update() Test.say('old') end");
  Add("a", {script});
  Start();
  Frame();
  EXPECT_THAT(Said(), ElementsAre("old"));
  for (const char* const text :
       {"return", "return {on_update = 1}", "local",
        "return {properties = 1, on_update = function() end}"}) {
    files_["a.lua"] = text;
    EXPECT_FALSE(runner_->Reload(script).ok()) << text;
    Frame();
    EXPECT_THAT(Said(), ElementsAre("old")) << text;
  }
}

TEST_F(ScriptRunnerTest, ReloadRevivesFailedScripts) {
  const AssetRef broken = File("broken.lua", "error('x')");
  const AssetRef update =
      File("update.lua", "function S:on_update() error('x') end");
  const AssetRef start =
      File("start.lua", "function S:on_start() error('x') end");
  Add("a", {broken, update, start});
  Start();
  Frame();
  EXPECT_EQ(Errors().size(), 3);
  for (const AssetRef& script : {broken, update, start}) {
    File(script.path, "function S:on_start() Test.say('start " + script.path +
                          "') end\nfunction S:on_update() Test.say('" +
                          script.path + "') end");
    ASSERT_TRUE(runner_->Reload(script).ok());
  }
  Frame();
  // Only those that never started do so now.
  EXPECT_THAT(Said(), ElementsAre("start broken.lua", "start start.lua",
                                  "broken.lua", "update.lua", "start.lua"));
}

TEST_F(ScriptRunnerTest, ReloadOfAModuleReachesItsUsers) {
  File("counter.lua", "S.step = 1");
  Add("a", {File("a.lua", R"(
local counter = require("counter")
function S:on_update() Test.say(counter.step) end)")});
  runner_->SetScene(*scene_);
  runner_->Update(kDelta);
  File("counter.lua", "S.step = 5");
  ASSERT_EQ(runner_->Reload(Asset("counter.lua")), OkStatus());
  runner_->Update(kDelta);
  EXPECT_THAT(said_, ElementsAre("1", "5"));
}

TEST_F(ScriptRunnerTest, CallsBackLater) {
  std::vector<std::function<void()>> callbacks;
  runner_->functions().Add("Test.later", {"callback"}, "",
                           [&](const ScriptFunction& callback) {
                             callbacks.push_back(runner_->CallLater(callback));
                           });
  const AssetRef script = File("a.lua", R"(
function S:on_start()
  Test.later(function() Test.say(self.entity.name) end)
end)");
  Add("a", {script});
  const Entity b = Add("b", {script});
  runner_->SetScene(*scene_);
  runner_->Update(kDelta);
  ASSERT_EQ(callbacks.size(), 2);
  scene_->Destroy(b);
  for (const auto& callback : callbacks) callback();
  EXPECT_THAT(said_, IsEmpty());
  runner_->Update(kDelta);
  EXPECT_THAT(said_, ElementsAre("a"));
  runner_->Update(kDelta);
  EXPECT_THAT(said_, ElementsAre("a"));
}

TEST_F(ScriptRunnerTest, ReloadAllReadsModulesAgain) {
  files_["lib.lua"] = "return 1";
  Add("a", {File("a.lua", R"(
      local value = require('lib')
      function S:on_update() Test.say(value) end)")});
  Start();
  Frame();
  files_["lib.lua"] = "return 2";
  ASSERT_TRUE(runner_->ReloadAll().ok());
  Frame();
  EXPECT_THAT(Said(), ElementsAre("1", "2"));
}

TEST_F(ScriptRunnerTest, ReloadAllReturnsAnyError) {
  Add("a", {File("a.lua", ""), File("b.lua", "")});
  Start();
  Frame();
  for (const std::string path : {"a.lua", "b.lua"}) {
    const std::string good = std::exchange(files_[path], "local");
    EXPECT_FALSE(runner_->ReloadAll().ok()) << path;
    files_[path] = good;
    EXPECT_TRUE(runner_->ReloadAll().ok()) << path;
  }
}

// ---- For the console and agents ---------------------------------------------

TEST_F(ScriptRunnerTest, EvaluatesCode) {
  EXPECT_EQ(runner_->Evaluate("1").status().code(),
            StatusCode::kFailedPrecondition);
  const Entity player = Add("player", {});
  Start();
  EXPECT_EQ(*runner_->Evaluate("1 + 2"), 3);
  EXPECT_EQ(*runner_->Evaluate("local a = 2; return a * 2"), 4);
  EXPECT_EQ(*runner_->Evaluate("Test.say('hello')"), nullptr);
  EXPECT_THAT(Said(), ElementsAre("hello"));

  const std::string id = scene_->Id(player).ToString();
  EXPECT_EQ(*runner_->Evaluate("Scene.find('player')"),
            Json({{"entity", id}, {"name", "player"}}));
  EXPECT_EQ(*runner_->Evaluate("Vec3(1, 2, 3)"), Json({1, 2, 3}));
  EXPECT_EQ(*runner_->Evaluate("Scene.find('player').Transform.scale"),
            Json({1, 1, 1}));
  EXPECT_EQ((*runner_->Evaluate("Scene.find('player').Transform"))["scale"],
            Json({1, 1, 1}));
  EXPECT_EQ(*runner_->Evaluate("{ 0/0, 1/0, -1/0, print }"),
            Json({"nan", "inf", "-inf", "(function)"}));
  // Changes the scene.
  EXPECT_EQ(*runner_->Evaluate(
                "local e = Scene.find('player'); e.name = 'x'; return e.name"),
            "x");

  EXPECT_THAT(runner_->Evaluate("1 +").status().message(),
              HasSubstr("console:1:"));
  EXPECT_THAT(runner_->Evaluate("error('oops')").status().message(),
              HasSubstr("oops"));
  EXPECT_FALSE(runner_->Evaluate("while true do end").ok());
}

TEST_F(ScriptRunnerTest, DescribesAnyTable) {
  Start();
  EXPECT_EQ(*runner_->Evaluate("{ [1] = 'a', [3] = 'b', c = { true } }"),
            Json({{"1", "a"}, {"3", "b"}, {"c", {true}}}));
  EXPECT_EQ(*runner_->Evaluate("local t = {}; t.t = t; return t"),
            Json({{"t", "(the table around this)"}}));
  EXPECT_EQ(*runner_->Evaluate("local t = {}; return { a = t, b = t }"),
            Json({{"a", Json::object()}, {"b", Json::object()}}));
  // Without calling anything of the table.
  EXPECT_EQ(*runner_->Evaluate("setmetatable({ a = 1 }, "
                               "{ __index = function() error('no') end })"),
            Json({{"a", 1}}));
  const Json large = *runner_->Evaluate(
      "local t = {}; for i = 1, 100000 do t[i] = i end; return t");
  EXPECT_EQ(large.size(), 2000u);
  const Json deep = *runner_->Evaluate(
      "local t = {}; for i = 1, 1000 do t = { t } end; return t");
  EXPECT_THAT(deep.dump(), HasSubstr("(table)"));
}

TEST_F(ScriptRunnerTest, TellsTheStateOfScripts) {
  const AssetRef counter = File("counter.lua", R"(
    S.properties = { step = { type = 'int', default = 2 } }
    function S:on_update() self.count = (self.count or 0) + self.step end)");
  const AssetRef broken =
      File("broken.lua", "function S:on_update() error('oops') end");
  const Entity entity = Add("a", {counter, broken});
  EXPECT_THAT(runner_->StatesOf(entity), IsEmpty());
  Start();
  // Asking creates nothing.
  std::vector<ScriptRunner::State> states = runner_->StatesOf(entity);
  ASSERT_EQ(states.size(), 2u);
  EXPECT_EQ(states[0].fields, Json::object());
  EXPECT_FALSE(states[0].has_failed);
  EXPECT_EQ(loads_, 0);

  Frame();
  Frame();
  states = runner_->StatesOf(entity);
  ASSERT_EQ(states.size(), 2u);
  EXPECT_EQ(states[0].script, counter);
  EXPECT_EQ(states[0].fields["count"], 4);
  EXPECT_EQ(states[0].fields["step"], 2);
  EXPECT_EQ(states[0].fields["entity"]["name"], "a");
  EXPECT_FALSE(states[0].has_failed);
  EXPECT_TRUE(states[1].has_failed);
  EXPECT_THAT(runner_->StatesOf(scene_->Create("b")), IsEmpty());
  EXPECT_THAT(runner_->StatesOf(kNullEntity), IsEmpty());
}

}  // namespace
}  // namespace moengine
