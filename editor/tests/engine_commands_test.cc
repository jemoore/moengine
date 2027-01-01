#include "moengine/editor/engine_commands.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <string_view>

#include "moengine/core/file_system.h"
#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/editor/command_registry.h"
#include "moengine/editor/editor_session.h"
#include "moengine/platform/input_types.h"
#include "moengine/runtime/game.h"
#include "moengine/scene/component_registry.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::HasSubstr;
using testing::StartsWith;

class EngineCommandsTest : public testing::Test {
 protected:
  EngineCommandsTest() {
    RegisterEngineComponents(components_);
    RegisterEngineCommands(registry_, components_);
  }

  StatusOr<Json> Run(std::string_view command, const Json& parameters) {
    return registry_.Run(session_, command, parameters, "test");
  }

  TempDir directory_;
  ComponentRegistry components_;
  CommandRegistry registry_;
  EditorSession session_{{.files = *FileSystem::Open(directory_.path()),
                          .components = &components_,
                          .read_prefab = {},
                          .refresh_assets = {}}};
};

TEST_F(EngineCommandsTest, DescribesTheEngine) {
  const auto all = Run("engine.describe", Json::object());
  ASSERT_EQ(all.status(), OkStatus());
  EXPECT_THAT((*all)["guide"].get<std::string>(), HasSubstr("+Y is up"));
  EXPECT_THAT((*all)["version"].get<std::string>(), HasSubstr("."));
  EXPECT_THAT(
      (*all)["components"]["PointLight"]["description"].get<std::string>(),
      HasSubstr("all directions"));
  // Whatever is listed can be read.
  ASSERT_GT((*all)["sections"].size(), 30u);
  for (const Json& section : (*all)["sections"]) {
    const auto text = Run("docs.read", {{"section", section}});
    ASSERT_EQ(text.status(), OkStatus()) << section;
    EXPECT_FALSE((*text)["text"].get<std::string>().empty());
    EXPECT_FALSE((*text)["text"].get<std::string>().ends_with('\n'));
  }

  const auto some =
      Run("engine.describe", {{"components", {"PointLight", "Camera"}}});
  ASSERT_EQ(some.status(), OkStatus());
  EXPECT_EQ((*some)["components"].size(), 2u);
  EXPECT_EQ(
      (*some)["components"]["PointLight"]["properties"]["intensity"]["type"],
      "number");
  EXPECT_THAT(
      Run("engine.describe", {{"components", {"Camrea"}}}).status().message(),
      HasSubstr("did you mean \"Camera\"?"));
}

// Agents have no other way to find them.
TEST_F(EngineCommandsTest, DocumentsAllKeysAndButtons) {
  const auto section =
      Run("docs.read", {{"section", "Guide: Keys and buttons"}});
  ASSERT_EQ(section.status(), OkStatus());
  const std::string text = (*section)["text"];
  for (size_t i = 0; i < kButtonCount; ++i) {
    const std::string name(ButtonName(static_cast<Button>(i)));
    // The text only has the ends of long rows, such as `F1` to `F12`.
    const bool is_in_row = name.size() == 1 ||
                           (name.size() <= 3 && name.starts_with('F')) ||
                           (name.starts_with("Keypad") && name.size() == 7);
    if (!is_in_row) {
      EXPECT_THAT(text, HasSubstr("`" + name + "`"));
    }
  }
  for (size_t i = 0; i < kGamepadAxisCount; ++i) {
    const std::string name(GamepadAxisName(static_cast<GamepadAxis>(i)));
    EXPECT_THAT(text, HasSubstr("`" + name + "`"));
  }
}

TEST_F(EngineCommandsTest, ReadsTheDocumentation) {
  const auto physics = Run("docs.read", {{"section", "Lua: Physics"}});
  ASSERT_EQ(physics.status(), OkStatus());
  EXPECT_THAT((*physics)["text"].get<std::string>(), StartsWith("- `Physics."));
  EXPECT_THAT(
      Run("docs.read", {{"section", "Lua: Phisics"}}).status().message(),
      HasSubstr("did you mean \"Lua: Physics\"?"));
}

TEST_F(EngineCommandsTest, SearchesTheDocumentation) {
  auto found = Run("docs.search", {{"query", " RAYCAST_all "}});
  ASSERT_EQ(found.status(), OkStatus());
  EXPECT_EQ((*found)["total"], 1);
  EXPECT_EQ((*found)["matches"][0]["section"], "Lua: Physics");
  // The entry with its explanation, but not the ones next to it.
  const std::string text = (*found)["matches"][0]["text"];
  EXPECT_THAT(text, StartsWith("- `Physics.raycast_all("));
  EXPECT_THAT(text, HasSubstr("\n"));
  EXPECT_THAT(text, testing::Not(HasSubstr("\n- ")));

  // All words, also those of the heading.
  found = Run("docs.search", {{"query", "timer seconds"}, {"limit", 1}});
  ASSERT_EQ(found.status(), OkStatus());
  EXPECT_EQ((*found)["matches"].size(), 1u);
  EXPECT_GT((*found)["total"], 1);
  // Entries with only some of the words are left out.
  found = Run("docs.search", {{"query", "raycast_all physics"}});
  ASSERT_EQ(found.status(), OkStatus());
  EXPECT_EQ((*found)["total"], 1);
  // Words that are nowhere do not matter if others are found.
  EXPECT_EQ(
      (*Run("docs.search", {{"query", "raycast_all nosuchword"}}))["total"], 1);
  EXPECT_EQ((*Run("docs.search", {{"query", "nosuchword"}}))["total"], 0);
  EXPECT_FALSE(Run("docs.search", {{"query", "  "}}).ok());
}

}  // namespace
}  // namespace moengine
