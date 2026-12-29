#include "moengine/script/scene_functions.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/log.h"
#include "moengine/core/math.h"
#include "moengine/reflect/type_registry.h"
#include "moengine/scene/component_registry.h"
#include "moengine/scene/components.h"
#include "moengine/scene/prefab.h"
#include "moengine/scene/scene.h"
#include "moengine/script/function_registry.h"
#include "moengine/script/math_functions.h"
#include "moengine/script/script_vm.h"

namespace moengine {
namespace {

using testing::HasSubstr;

enum class Mood { kHappy, kSad };

struct Part {
  int count = 1;
  std::string label = "none";
};

// Has a field of each kind.
struct Everything {
  bool flag = false;
  int number = 1;
  float amount = 0.5f;
  std::string text;
  Mood mood = Mood::kHappy;
  Vec2 v2 = Vec2(0);
  Vec3 v3 = Vec3(0);
  Vec4 v4 = Vec4(0);
  Quat rotation = glm::identity<Quat>();
  Color color;
  EntityId friend_id;
  AssetRef asset;
  std::vector<Part> parts;
  std::optional<float> maybe;
};

AssetRef Asset(std::string_view path) {
  return {.id = AssetId(*Uuid::Parse("0195d6c8-0000-4000-8000-000000000001")),
          .path = std::string(path)};
}

class SceneFunctionsTest : public testing::Test {
 protected:
  SceneFunctionsTest() {
    TypeRegistry& types = components_.types();
    types.Enum<Mood>("Mood")
        .Value("happy", Mood::kHappy)
        .Value("sad", Mood::kSad);
    types.Struct<Part>("Part")
        .Field("count", &Part::count)
        .Field("label", &Part::label);
    components_.Component<Everything>("Everything")
        .Field("flag", &Everything::flag)
        .Field("number", &Everything::number)
        .Range(0, 10)
        .Field("amount", &Everything::amount)
        .Field("text", &Everything::text)
        .Field("mood", &Everything::mood)
        .Field("v2", &Everything::v2)
        .Field("v3", &Everything::v3)
        .Field("v4", &Everything::v4)
        .Field("rotation", &Everything::rotation)
        .Field("color", &Everything::color)
        .Field("friend", &Everything::friend_id)
        .Field("asset", &Everything::asset)
        .Asset("Mesh")
        .Field("parts", &Everything::parts)
        .Field("maybe", &Everything::maybe);
    context_.scene = &scene_;
    context_.find_asset = [](std::string_view path) -> StatusOr<AssetRef> {
      if (path == "models/box" || path == "prefabs/tree") return Asset(path);
      return Status(StatusCode::kNotFound,
                    "there is no asset \"" + std::string(path) + "\"");
    };
    RegisterMathFunctions(functions_);
    RegisterSceneFunctions(functions_, context_);
    functions_.AddProperty("Entity:lucky_number", "", [](Entity) { return 7; });
    vm_ = std::make_unique<ScriptVm>(functions_,
                                     ScriptVm::Options{.logger = &logger_});
  }

  // Runs code that fails unless everything is right.
  void Check(std::string_view code) {
    const std::string start =
        "local function same(a, b) return a:distance(b) < 1e-4 end "
        "local function turned(a, b) return a:angle(b) < 0.1 end ";
    const StatusOr<ScriptValue> result =
        vm_->Run(start + std::string(code), "test");
    EXPECT_TRUE(result.ok()) << code << "\n" << result.status();
  }
  std::string Error(std::string_view code) {
    const StatusOr<ScriptValue> value = vm_->Run(code, "test");
    return value.ok() ? "no error" : value.status().message();
  }

  Logger logger_;
  ComponentRegistry components_;
  Scene scene_{components_};
  ScriptContext context_;
  FunctionRegistry functions_;
  std::unique_ptr<ScriptVm> vm_;
};

TEST_F(SceneFunctionsTest, CreatesAndFindsEntities) {
  Check(
      "local a = Scene.create('a') local b = Scene.create('b', a) "
      "assert(b:parent() == a and a:parent() == nil) "
      "assert(a:children()[1] == b and #b:children() == 0) "
      "assert(Scene.find('b') == b and Scene.find('c') == nil) "
      "assert(a ~= b and a:is_valid()) assert(#a:id() == 36)");
  EXPECT_EQ(scene_.size(), 2);
}

TEST_F(SceneFunctionsTest, EntitiesAreKeysOfTables) {
  Check(
      "local a = Scene.create('a') local t = {[a] = 5} "
      "assert(t[Scene.find('a')] == 5)");
}

TEST_F(SceneFunctionsTest, CreatedEntitiesHaveTheSameIdsInEachRun) {
  Check("Scene.create('a') Scene.create('b')");
  Scene other(components_);
  ScriptContext context;
  context.scene = &other;
  FunctionRegistry functions;
  RegisterSceneFunctions(functions, context);
  ScriptVm vm(functions, {.logger = &logger_});
  ASSERT_TRUE(vm.Run("Scene.create('a') Scene.create('b')", "test").ok());
  EXPECT_EQ(other.Id(other.Roots()[0]), scene_.Id(scene_.Roots()[0]));
  EXPECT_EQ(other.Id(other.Roots()[1]), scene_.Id(scene_.Roots()[1]));
  EXPECT_NE(other.Id(other.Roots()[0]), other.Id(other.Roots()[1]));
}

TEST_F(SceneFunctionsTest, DestroysLater) {
  Check(
      "local a = Scene.create('a') Scene.create('b', a) a:destroy() "
      "assert(a:is_valid())");
  scene_.ApplyQueuedDestroys();
  EXPECT_EQ(scene_.size(), 0);
}

TEST_F(SceneFunctionsTest, DestroyedEntitiesAreErrors) {
  const Entity entity = scene_.Create("a");
  const StatusOr<ScriptValue> use = vm_->Run(
      "local a = Scene.find('a') local t = a.Transform "
      "return function(f) return f(a, t) end",
      "test");
  ASSERT_TRUE(use.ok());
  scene_.Destroy(entity);
  const auto call = [&](std::string_view body) {
    const StatusOr<ScriptValue> f =
        vm_->Run("return function(a, t) " + std::string(body) + " end", "test");
    return vm_->Call(std::get<ScriptFunction>(*use), {*f});
  };
  EXPECT_EQ(*call("return a:is_valid()"), ScriptValue(false));
  EXPECT_EQ(*call("return tostring(a)"), ScriptValue("Entity"));
  for (const char* const body : {"a:destroy()",
                                 "a:id()",
                                 "return a.name",
                                 "a.name = 'b'",
                                 "return a.Transform",
                                 "a:add('Everything')",
                                 "a:remove('Everything')",
                                 "a:has('Everything')",
                                 "a:get('Everything')",
                                 "a:parent()",
                                 "a:set_parent(nil)",
                                 "Scene.create('b'):set_parent(a)",
                                 "a:children()",
                                 "a:has_tag('x')",
                                 "a:add_tag('x')",
                                 "a:remove_tag('x')",
                                 "Scene.create('b', a)",
                                 "return t.position",
                                 "t.position = Vec3.zero",
                                 "return t.world_position",
                                 "t:translate(Vec3.up)",
                                 "t:entity()",
                                 "Scene.create('b').Transform:look_at(a)"}) {
    EXPECT_THAT(call(body).status().message(),
                HasSubstr("the entity was destroyed"))
        << body;
  }
}

TEST_F(SceneFunctionsTest, NeedsAScene) {
  scene_.Create("a");
  context_.scene = nullptr;
  EXPECT_THAT(Error("Scene.create('a')"), HasSubstr("there is no scene"));
  EXPECT_THAT(Error("Scene.find('a')"), HasSubstr("there is no scene"));
}

TEST_F(SceneFunctionsTest, NamesAndTags) {
  Check(
      "local a = Scene.create('a') a.name = 'b' assert(a.name == 'b') "
      "a:add_tag('red') a:add_tag('red') a:add_tag('big') "
      "assert(#a.Name.tags == 2 and a:has_tag('red')) "
      "a:remove_tag('red') a:remove_tag('none') "
      "assert(not a:has_tag('red') and a:has_tag('big')) "
      "local found = Scene.find_all_with_tag('big') "
      "assert(#found == 1 and found[1] == a) "
      "assert(#Scene.find_all_with_tag('red') == 0)");
}

TEST_F(SceneFunctionsTest, Components) {
  Check(
      "local a = Scene.create('a') "
      "assert(not a:has('Everything') and a:get('Everything') == nil) "
      "local e = a:add('Everything', {number = 5}) "
      "assert(e.number == 5 and e.amount == 0.5) "
      "assert(a:has('Everything') and a:get('Everything') == e) "
      "assert(a.Everything == e and e:entity() == a) "
      "assert(Scene.find_all_with('Everything')[1] == a) "
      "assert(#Scene.find_all_with('Transform') == 1) "
      "a:remove('Everything') assert(not a:has('Everything')) "
      "assert(select(2, pcall(function() return e.number end)):find("
      "'the Everything was removed'))");
  EXPECT_THAT(Error("return Scene.find('a').Everything"),
              HasSubstr("the entity \"a\" has no Everything"));
  EXPECT_THAT(Error("return Scene.find('a').Everythin"),
              HasSubstr("did you mean \"Everything\""));
  EXPECT_THAT(Error("Scene.find('a'):add('Everythin')"),
              HasSubstr("did you mean \"Everything\""));
  EXPECT_THAT(Error("Scene.find('a'):add('Everything', {numbr = 1})"),
              HasSubstr("did you mean \"number\""));
  EXPECT_THAT(Error("Scene.find('a'):add('Transform')"), HasSubstr("already"));
  EXPECT_THAT(Error("Scene.find('a'):remove('Transform')"),
              testing::Not(HasSubstr("no error")));
  EXPECT_THAT(Error("Scene.find('a').health = 5"),
              HasSubstr("keep your own data in the script"));
  Check("assert(Scene.find('a').lucky_number == 7)");
  EXPECT_THAT(Error("Scene.find('a').lucky_number = 8"),
              HasSubstr("Entity.lucky_number cannot be changed"));
}

TEST_F(SceneFunctionsTest, FieldsOfAllKinds) {
  Check(
      "local a = Scene.create('a') local e = a:add('Everything') "
      "e.flag = true assert(e.flag == true) "
      "e.number = 7 assert(math.type(e.number) == 'integer') "
      "e.amount = 1 assert(e.amount == 1) "
      "e.text = 'hi' assert(e.text == 'hi') "
      "e.mood = 'sad' assert(e.mood == 'sad') "
      "e.v2 = Vec2(1, 2) assert(e.v2 == Vec2(1, 2)) "
      "e.v3 = Vec3(1, 2, 3) assert(e.v3.z == 3) "
      "e.v4 = Vec4(1, 2, 3, 4) assert(e.v4 == Vec4(1, 2, 3, 4)) "
      "e.rotation = Quat(0, 1, 0, 0) assert(e.rotation.y == 1) "
      "e.color = Color.red assert(e.color == Color.red) "
      "assert(e.friend == nil) e.friend = a assert(e.friend == a) "
      "e.friend = nil assert(e.friend == nil) "
      "assert(e.asset == nil) e.asset = 'models/box' "
      "assert(e.asset == 'models/box') "
      "e.asset = nil assert(e.asset == nil) "
      "e.parts = {{count = 2}, {label = 'x'}} "
      "assert(#e.parts == 2 and e.parts[1].count == 2 "
      "and e.parts[2].label == 'x' and e.parts[2].count == 1) "
      "e.parts = {} assert(#e.parts == 0) "
      "assert(e.maybe == nil) e.maybe = 2 assert(e.maybe == 2) "
      "e.maybe = nil assert(e.maybe == nil)");
}

TEST_F(SceneFunctionsTest, WrongValuesChangeNothing) {
  Check("Scene.create('a'):add('Everything')");
  const std::vector<std::pair<std::string, std::string>> wrong = {
      {"number = 'x'", "number: must be of type integer, not string"},
      {"number = 1.5", "must be of type integer"},
      {"number = 11", "number"},
      {"flag = 1", "must be of type boolean"},
      {"amount = 0/0", "amount"},
      {"mood = 'angry'", "mood"},
      {"v3 = Vec2(1, 2)", "must be of type Vec3, not Vec2"},
      {"rotation = Quat(0, 0, 0, 9)", "rotation"},
      {"asset = 'models/none'", "there is no asset"},
      {"asset = 5", "must be of type string"},
      {"friend = 'a'", "must be of type Entity"},
      {"parts = {{count = 'x'}}", "parts: [1]: count: must be"},
      {"parts = {{cuont = 1}}", "did you mean \"count\""},
      {"parts = 5", "must be of type list"},
      {"nothing = 5", "Everything has no field \"nothing\""},
  };
  for (const auto& [code, message] : wrong) {
    EXPECT_THAT(Error("Scene.find('a').Everything." + code), HasSubstr(message))
        << code;
  }
  EXPECT_THAT(Error("return Scene.find('a').Everything.numbr"),
              HasSubstr("did you mean \"number\""));
  const auto& everything = *scene_.TryGet<Everything>(scene_.Roots()[0]);
  EXPECT_EQ(everything.number, 1);
  EXPECT_TRUE(everything.parts.empty());
}

TEST_F(SceneFunctionsTest, Hierarchy) {
  Check(
      "local a = Scene.create('a') local b = Scene.create('b') "
      "a.Transform.position = Vec3(1, 0, 0) "
      "b:set_parent(a, true) assert(b.Transform.position == Vec3(-1, 0, 0)) "
      "b:set_parent(nil) assert(b:parent() == nil) "
      "assert(b.Transform.position == Vec3(-1, 0, 0)) "
      "b:set_parent(a) assert(b.Transform.world_position == Vec3.zero)");
  EXPECT_THAT(Error("Scene.find('a'):set_parent(Scene.find('b'))"),
              HasSubstr("Entity:set_parent: "));
}

TEST_F(SceneFunctionsTest, TransformInTheWorld) {
  Check(
      "local a = Scene.create('a').Transform "
      "local b = Scene.create('b', a:entity()).Transform "
      "a.position = Vec3(10, 0, 0) a.euler = Vec3(0, 90, 0) "
      "a.scale = Vec3(2, 2, 2) "
      "assert(same(a.euler, Vec3(0, 90, 0))) "
      "b.position = Vec3(0, 0, -1) "
      "assert(same(b.world_position, Vec3(8, 0, 0))) "
      "b.world_position = Vec3(10, 4, 0) "
      "assert(same(b.position, Vec3(0, 2, 0))) "
      "assert(turned(b.world_rotation, a.rotation)) "
      "b.world_rotation = Quat.identity "
      "assert(same(b.euler, Vec3(0, -90, 0))) "
      "assert(same(a:forward(), Vec3.left)) "
      "assert(same(a:right(), Vec3.forward)) "
      "assert(same(a:up(), Vec3.up)) "
      "assert(same(b:forward(), Vec3.forward))");
}

TEST_F(SceneFunctionsTest, MovesAndTurns) {
  Check(
      "local t = Scene.create('a').Transform "
      "t:translate(Vec3(1, 2, 3)) t:translate(Vec3(1, 0, 0)) "
      "assert(t.position == Vec3(2, 2, 3)) "
      "t:rotate(Vec3.up, 90) assert(same(t:forward(), Vec3.left)) "
      // Around its own axis, not that of the world.
      "t:rotate(Vec3.right, 90) assert(same(t:forward(), Vec3.up)) "
      "t:look_at(Vec3(2, 2, 9)) assert(same(t:forward(), Vec3.back)) "
      "local b = Scene.create('b') b.Transform.position = Vec3(9, 2, 3) "
      "t:look_at(b) assert(same(t:forward(), Vec3.right)) "
      "t:look_at(Vec3(2, 0, 3), Vec3.right) "
      "assert(same(t:up(), Vec3.right))");
  EXPECT_THAT(Error("Scene.find('a').Transform:rotate(Vec3.zero, 1)"),
              HasSubstr("axis"));
  EXPECT_THAT(Error("local t = Scene.find('a').Transform "
                    "t:look_at(t.position)"),
              HasSubstr("same place"));
  EXPECT_THAT(Error("Scene.find('a').Transform:look_at(5)"),
              HasSubstr("must be a Vec3 or an Entity"));
  EXPECT_THAT(Error("Scene.find('a').Transform:translate(Vec3(0/0, 0, 0))"),
              HasSubstr("position"));
  EXPECT_THAT(Error("Scene.find('a').Transform.translate("
                    "Scene.find('a').Name, Vec3.up)"),
              HasSubstr("needs a Transform, not a Name"));
}

TEST_F(SceneFunctionsTest, ParentsWithoutSize) {
  Check(
      "local a = Scene.create('a') a.Transform.scale = Vec3(0, 1, 1) "
      "Scene.create('b', a)");
  EXPECT_THAT(Error("Scene.find('b').Transform.world_position = Vec3.up"),
              HasSubstr("scale of zero"));
}

class SpawnTest : public SceneFunctionsTest {
 protected:
  SpawnTest() {
    auto source = std::make_unique<Scene>(components_);
    prefab_ = std::make_shared<Prefab>();
    prefab_->root = source->Create("Tree");
    source->Create("Leaf", prefab_->root);
    source->Edit<Transform>(prefab_->root, [](Transform& transform) {
      transform.position = Vec3(0, 1, 0);
      transform.scale = Vec3(3);
    });
    prefab_->scene = std::move(source);
    context_.load_prefab =
        [this](
            const AssetRef& asset) -> StatusOr<std::shared_ptr<const Prefab>> {
      if (asset.path == "prefabs/tree") return prefab_;
      return Status(StatusCode::kInvalidArgument, "not a prefab");
    };
  }
  std::shared_ptr<Prefab> prefab_;
};

TEST_F(SpawnTest, SpawnsPrefabs) {
  Check(
      "local a = Scene.spawn('prefabs/tree') "
      "assert(a.name == 'Tree' and a:children()[1].name == 'Leaf') "
      "assert(a.Transform.position == Vec3(0, 1, 0)) "
      "local b = Scene.spawn('prefabs/tree', {position = Vec3(1, 2, 3), "
      "rotation = Quat(0, 1, 0, 0), name = 'B', parent = a}) "
      "assert(b.name == 'B' and b:parent() == a) "
      "assert(b.Transform.position == Vec3(1, 2, 3)) "
      "assert(b.Transform.rotation.y == 1) "
      "assert(b.Transform.scale == Vec3(3, 3, 3)) "
      "local c = Scene.spawn('prefabs/tree', {scale = Vec3.one}) "
      "assert(c.Transform.scale == Vec3.one)");
}

TEST_F(SpawnTest, MistakesCreateNothing) {
  EXPECT_THAT(Error("Scene.spawn('prefabs/none')"),
              HasSubstr("there is no asset"));
  EXPECT_THAT(Error("Scene.spawn('models/box')"), HasSubstr("not a prefab"));
  EXPECT_THAT(Error("Scene.spawn('prefabs/tree', {positon = Vec3.zero})"),
              HasSubstr("did you mean \"position\""));
  EXPECT_THAT(Error("Scene.spawn('prefabs/tree', {position = 5})"),
              HasSubstr("option \"position\" must be of type Vec3"));
  EXPECT_THAT(
      Error("Scene.spawn('prefabs/tree', {position = Vec3(1/0, 0, 0)})"),
      HasSubstr("position"));
  EXPECT_EQ(scene_.size(), 0);
  context_.load_prefab = nullptr;
  EXPECT_THAT(Error("Scene.spawn('prefabs/tree')"),
              HasSubstr("there are no prefabs"));
}

}  // namespace
}  // namespace moengine
