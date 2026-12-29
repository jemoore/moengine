#include "moengine/script/function_registry.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;

StatusOr<ScriptValue> Call(const FunctionRegistry& functions,
                           std::string_view name,
                           const std::vector<ScriptValue>& arguments) {
  return functions.functions().find(name)->second.call(arguments);
}

TEST(FunctionRegistryTest, DescribesFunctions) {
  FunctionRegistry functions;
  functions.Add(
      "Thing:act", {"self", "count", "names", "options"}, "Does something.",
      [](Entity, int, const std::vector<std::string>&,
         const std::optional<ScriptTable>&) -> StatusOr<std::optional<Vec3>> {
        return std::nullopt;
      });
  const ScriptFunctionInfo& info = functions.functions().at("Thing:act");
  EXPECT_EQ(info.module, "Thing");
  EXPECT_EQ(info.name, "act");
  EXPECT_TRUE(info.is_method);
  EXPECT_EQ(info.doc, "Does something.");
  EXPECT_EQ(info.returns, "Vec3");
  EXPECT_TRUE(info.can_return_nil);
  std::vector<std::string> parameters;
  parameters.reserve(info.parameters.size());
  for (const ScriptParameter& parameter : info.parameters) {
    parameters.push_back(parameter.name + ": " + parameter.type +
                         (parameter.optional ? "?" : ""));
  }
  EXPECT_THAT(parameters,
              ElementsAre("self: Entity", "count: integer",
                          "names: list of string", "options: table?"));
}

TEST(FunctionRegistryTest, ConvertsBothWays) {
  FunctionRegistry functions;
  functions.Add("Test.repeated", {"text", "times"}, "",
                [](const std::string& text, std::optional<uint8_t> times) {
                  return std::vector<std::string>(times.value_or(1), text);
                });
  functions.Add("Test.half", {"x"}, "", [](float x) { return x / 2; });
  functions.Add("Test.nothing", {}, "", [] {});
  functions.Add("Test.type", {"value"}, "", [](const ScriptValue& value) {
    return std::string(TypeNameOf(value));
  });
  EXPECT_EQ(*Call(functions, "Test.repeated", {"a", 2}),
            ScriptValue(ScriptList{"a", "a"}));
  EXPECT_EQ(*Call(functions, "Test.repeated", {"a", ScriptValue()}),
            ScriptValue(ScriptList{"a"}));
  EXPECT_EQ(*Call(functions, "Test.repeated", {"a", 2.0}),
            ScriptValue(ScriptList{"a", "a"}));
  EXPECT_EQ(*Call(functions, "Test.half", {3}), ScriptValue(1.5));
  EXPECT_TRUE(Call(functions, "Test.nothing", {})->is_nil());
  EXPECT_EQ(*Call(functions, "Test.type", {ScriptValue()}), ScriptValue("nil"));
  EXPECT_EQ(*Call(functions, "Test.type", {Vec3(1)}), ScriptValue("Vec3"));
}

TEST(FunctionRegistryTest, NamesWrongArguments) {
  FunctionRegistry functions;
  functions.Add("Test.f", {"direction", "count"}, "",
                [](const Vec3&, std::optional<uint8_t>) {});
  EXPECT_EQ(Call(functions, "Test.f", {1.5, 1}).status().message(),
            "argument 1 (direction) must be a Vec3, not number");
  for (const ScriptValue& wrong :
       {ScriptValue(1.5), ScriptValue(256), ScriptValue(-1), ScriptValue(1e30),
        ScriptValue("1"), ScriptValue(true)}) {
    EXPECT_THAT(Call(functions, "Test.f", {Vec3(0), wrong}).status().message(),
                HasSubstr("argument 2 (count) must be an integer"));
  }
}

TEST(FunctionRegistryTest, DescribesProperties) {
  FunctionRegistry functions;
  functions.AddProperty("Thing:size", "How big.",
                        [](Entity) { return std::optional<float>(); });
  const ScriptPropertyInfo& info = functions.properties().at("Thing:size");
  EXPECT_EQ(info.module, "Thing");
  EXPECT_EQ(info.name, "size");
  EXPECT_TRUE(info.is_method);
  EXPECT_EQ(info.doc, "How big.");
  EXPECT_EQ(info.type, "number");
  EXPECT_TRUE(info.can_be_nil);
  EXPECT_FALSE(info.set);
  EXPECT_EQ(functions.FindProperty("Thing", true, "size"), &info);
  EXPECT_EQ(functions.FindProperty("Thing", false, "size"), nullptr);
}

TEST(FunctionRegistryTest, ConvertsLists) {
  using Numbers = ScriptType<std::vector<double>>;
  EXPECT_THAT(*Numbers::From(ScriptList{1, 2.5}), ElementsAre(1, 2.5));
  EXPECT_TRUE(Numbers::From(ScriptTable())->empty());
  EXPECT_FALSE(Numbers::From(ScriptList{1, "2"}));
  EXPECT_FALSE(Numbers::From(ScriptValue()));
}

TEST(ScriptTableTest, KeepsNamesSorted) {
  ScriptTable table;
  table.Set("b", 1);
  table.Set("a", 2);
  table.Set("b", 3);
  ASSERT_EQ(table.fields.size(), 2);
  EXPECT_EQ(table.fields[0].name, "a");
  EXPECT_EQ(*table.Find("b"), ScriptValue(3));
  EXPECT_EQ(table.Find("c"), nullptr);
}

TEST(FunctionRegistryDeathTest, CatchesMisuse) {
  FunctionRegistry functions;
  functions.Add("Test.f", {}, "", [] {});
  EXPECT_DEATH(functions.Add("Test.f", {}, "", [] {}), "taken");
  EXPECT_DEATH(functions.Add("Test:f", {"self"}, "", [](int) {}), "taken");
  EXPECT_DEATH(functions.AddConstant("Test.f", "", 1), "taken");
  EXPECT_DEATH(functions.AddProperty("Test:f", "", [](int x) { return x; }),
               "taken");
  EXPECT_DEATH(functions.Add("f", {}, "", [] {}), "module");
  EXPECT_DEATH(functions.Add("Test.g", {}, "", [](int) {}), "name");
  EXPECT_DEATH(functions.Add("Test:g", {}, "", [] {}), "method");
  EXPECT_DEATH(
      functions.Add("Test.g", {"a", "b"}, "", [](std::optional<int>, int) {}),
      "come last");
}

}  // namespace
}  // namespace moengine
