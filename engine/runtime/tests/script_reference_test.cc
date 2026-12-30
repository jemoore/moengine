#include "moengine/script/script_reference.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>

#include "moengine/core/file_system.h"
#include "moengine/runtime/game.h"

namespace moengine {
namespace {

using testing::HasSubstr;

// If this fails, run it with MOENGINE_UPDATE_GOLDENS=1 and commit the file.
TEST(ScriptReferenceTest, FileIsUpToDate) {
  ComponentRegistry components;
  RegisterEngineComponents(components);
  Logger logger;
  AssetStore assets(logger, nullptr, [](const AssetId&) {
    return Status(StatusCode::kNotFound, "there are no assets");
  });
  Game game({.components = &components,
             .logger = &logger,
             .assets = &assets,
             .read_scene = [](std::string_view) {
               return Status(StatusCode::kNotFound, "there are no scenes");
             }});
  const std::string actual = WriteScriptReference(
      std::as_const(game.scripts()).functions(), components.types());
  // One of each kind.
  EXPECT_THAT(actual, HasSubstr("- `on_update(delta)`"));
  EXPECT_THAT(actual, HasSubstr("- `Vec3.up`"));
  EXPECT_THAT(actual, HasSubstr("- `Time.scale: number`"));
  EXPECT_THAT(actual, HasSubstr("- `Entity:id() -> string`"));
  EXPECT_THAT(actual, HasSubstr("- `intensity`: number, from 0 to"));
  EXPECT_THAT(actual, HasSubstr("### MaterialOverride"));

  const auto files = FileSystem::Open(MOENGINE_REFERENCE_DIRECTORY);
  ASSERT_EQ(files.status(), OkStatus());
  if (std::getenv("MOENGINE_UPDATE_GOLDENS")) {
    ASSERT_EQ(files->WriteFile("lua.md", actual), OkStatus());
    std::cout << "Updated lua.md\n";
    return;
  }
  const auto expected = files->ReadFile("lua.md");
  ASSERT_EQ(expected.status(), OkStatus());
  EXPECT_EQ(actual, *expected);
}

}  // namespace
}  // namespace moengine
