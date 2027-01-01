// Keeps what games and agents use from changing by accident.
// See docs/reference/compatibility.md.

#include <gtest/gtest.h>

#include <cstdlib>
#include <format>
#include <iostream>
#include <iterator>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

#include "moengine/core/file_system.h"
#include "moengine/core/job_system.h"
#include "moengine/core/json.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/editor.h"
#include "moengine/editor/log_history.h"
#include "moengine/reflect/type_info.h"
#include "moengine/runtime/game.h"

namespace moengine {
namespace {

// One line for each thing that others can rely on, such as a parameter.
using Lines = std::set<std::string>;

std::string_view KindOf(const TypeInfo& type) {
  switch (type.kind) {
    case TypeKind::kBool:
      return "boolean";
    case TypeKind::kInt:
      return "integer";
    case TypeKind::kFloat:
      return "number";
    case TypeKind::kString:
      return "string";
    case TypeKind::kEnum:
      return "one of";
    case TypeKind::kVec2:
      return "Vec2";
    case TypeKind::kVec3:
      return "Vec3";
    case TypeKind::kVec4:
      return "Vec4";
    case TypeKind::kQuat:
      return "Quat";
    case TypeKind::kColor:
      return "Color";
    case TypeKind::kEntity:
      return "entity";
    case TypeKind::kAsset:
      return "asset";
    case TypeKind::kJson:
      return "table";
    case TypeKind::kList:
      return "list of ";
    case TypeKind::kOptional:
      return "optional ";
    case TypeKind::kStruct:
      return "struct ";
  }
  return "";
}

void AddStruct(const std::string& name, const StructInfo& type, Lines& lines);

// Also adds the names of an enum and the structs that the type contains.
std::string AddType(const std::string& owner, const TypeInfo& type,
                    Lines& lines) {
  std::string result(KindOf(type));
  if (type.element) result += AddType(owner, *type.element, lines);
  if (type.structure) {
    result += type.structure->name;
    AddStruct("struct " + type.structure->name, *type.structure, lines);
  }
  for (const auto& [name, value] : type.enum_values) {
    lines.insert(std::format("{} can be \"{}\"", owner, name));
  }
  return result;
}

void AddStruct(const std::string& name, const StructInfo& type, Lines& lines) {
  // Structs can contain themselves.
  if (!lines.insert(name).second) return;
  for (const FieldInfo& field : type.fields) {
    const std::string owner = name + "." + field.name;
    lines.insert(
        std::format("{}: {}", owner, AddType(owner, *field.type, lines)));
    if (field.required) lines.insert(owner + " is required");
    if (field.range) {
      lines.insert(std::format("{} is from {} to {}", owner, field.range->min,
                               field.range->max));
    }
    // Files leave out what has its default, so another one changes games.
    const StatusOr<std::string> value =
        WriteJson(field.default_value, JsonStyle::kCompact);
    if (!name.starts_with("result of ") && !field.required && value.ok() &&
        field.type->kind != TypeKind::kStruct) {
      lines.insert(std::format("{} is {} if left out", owner, *value));
    }
  }
}

void AddScripts(const FunctionRegistry& functions, Lines& lines) {
  for (const auto& [name, constant] : functions.constants()) {
    lines.insert("lua " + name);
  }
  for (const auto& [name, property] : functions.properties()) {
    lines.insert(std::format("lua {}: {}{}{}", name, property.type,
                             property.can_be_nil ? "?" : "",
                             property.set ? "" : ", read only"));
  }
  for (const auto& [name, function] : functions.functions()) {
    const std::string owner = "lua " + name;
    lines.insert(
        std::format("{} -> {}{}", owner,
                    function.returns.empty() ? "nothing" : function.returns,
                    function.can_return_nil ? "?" : ""));
    for (size_t i = 0; i < function.parameters.size(); ++i) {
      const ScriptParameter& parameter = function.parameters[i];
      lines.insert(
          std::format("{} parameter {}: {}", owner, i + 1, parameter.type));
      if (!parameter.optional) {
        lines.insert(std::format("{} parameter {} is required", owner, i + 1));
      }
    }
  }
}

Lines CurrentInterface() {
  Lines lines;
  Logger logger;
  const LogHistory log(1);
  JobSystem jobs(1);
  const Editor editor({.logger = &logger,
                       .log = &log,
                       .jobs = &jobs,
                       .create_renderer = [](const Renderer::Options&) {
                         return Status(StatusCode::kUnavailable, "no GPU");
                       }});
  for (const auto& [name, command] : editor.commands().commands()) {
    AddStruct("command " + name, *command.parameters, lines);
    AddStruct("result of " + name, *command.result, lines);
  }

  ComponentRegistry components;
  RegisterEngineComponents(components);
  for (const auto& [name, component] : components.types().components()) {
    AddStruct("component " + name, *component, lines);
  }
  AssetStore assets(logger, nullptr, [](const AssetId&) {
    return Status(StatusCode::kNotFound, "there are no assets");
  });
  Game game({.components = &components,
             .logger = &logger,
             .assets = &assets,
             .read_scene = [](std::string_view) {
               return Status(StatusCode::kNotFound, "there are no scenes");
             }});
  AddScripts(std::as_const(game.scripts()).functions(), lines);
  return lines;
}

// Whether everything that worked before still does with a new line.
bool IsAllowedToBeNew(const std::string& line, const Lines& before) {
  if (!line.ends_with(" is required")) return true;
  // Only if the whole command, struct or function is new.
  if (!line.starts_with("lua ")) {
    return !before.contains(line.substr(0, line.rfind('.')));
  }
  const std::string function =
      line.substr(0, line.find(" parameter ")) + " -> ";
  const auto it = before.lower_bound(function);
  return it == before.end() || !it->starts_with(function);
}

TEST(CompatibilityTest, OnlyNewThingsCanRequireMore) {
  const Lines before = {"command a.b", "command a.b.c: string",
                        "lua Entity:add -> nothing"};
  EXPECT_TRUE(IsAllowedToBeNew("command a.b.d: string", before));
  EXPECT_FALSE(IsAllowedToBeNew("command a.b.d is required", before));
  EXPECT_TRUE(IsAllowedToBeNew("command a.bc.d is required", before));
  EXPECT_FALSE(
      IsAllowedToBeNew("lua Entity:add parameter 2 is required", before));
  EXPECT_TRUE(
      IsAllowedToBeNew("lua Entity:add_all parameter 2 is required", before));
}

TEST(CompatibilityTest, NothingIsRemovedOrChanged) {
  const auto files = FileSystem::Open(MOENGINE_REFERENCE_DIRECTORY);
  ASSERT_EQ(files.status(), OkStatus());
  const Lines current = CurrentInterface();
  Lines expected;
  const auto text = files->ReadFile("interface.txt");
  ASSERT_EQ(text.status(), OkStatus());
  std::istringstream stream(*text);
  for (std::string line; std::getline(stream, line);) {
    if (!line.starts_with('#')) expected.insert(line);
  }

  for (const std::string& line : expected) {
    EXPECT_TRUE(current.contains(line))
        << "no longer true: " << line
        << "\nGames or agents may need it. See docs/reference/compatibility.md";
  }
  std::string added;
  for (const std::string& line : current) {
    if (expected.contains(line)) continue;
    EXPECT_TRUE(IsAllowedToBeNew(line, expected))
        << line << "\nWhat worked before would now fail.";
    added += line + '\n';
  }
  if (HasFailure()) return;
  if (std::getenv("MOENGINE_UPDATE_GOLDENS")) {
    std::string all =
        "# What games and agents rely on. See compatibility.md.\n";
    for (const std::string& line : current) all += line + '\n';
    ASSERT_EQ(files->WriteFile("interface.txt", all), OkStatus());
    std::cout << "Updated interface.txt\n";
    return;
  }
  EXPECT_EQ(added, "") << "Run this with MOENGINE_UPDATE_GOLDENS=1 to add them";
}

}  // namespace
}  // namespace moengine
