#include "source_panel.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <imgui.h>

#include <memory>
#include <string>
#include <string_view>

#include "moengine/core/file_system.h"
#include "moengine/editor/project.h"
#include "ui_test.h"

namespace moengine {
namespace {

class SourcePanelTest : public EditorUiTest {
 protected:
  void SetUp() override {
    EditorUiTest::SetUp();
    logger_.AddSink(std::shared_ptr<LogSink>(&log_, [](LogSink*) {}));
  }
  void Write(const std::string& path, const std::string& text) {
    Run("script.write", {{"path", path}, {"text", text}});
  }
  // The path and the line, or nothing.
  std::string Location(std::string_view message) {
    const auto location = FindLocation(editor_.project()->assets(), message);
    return location ? location->path + "|" + std::to_string(location->line)
                    : "";
  }
};

TEST_F(SourcePanelTest, FindsWhereAnErrorIs) {
  Write("scripts/door.lua", "return {}\n");
  Write("my scripts/a b.lua", "return {}\n");
  EXPECT_EQ(Location("scripts/door.lua:12: oh no"), "scripts/door.lua|12");
  EXPECT_EQ(Location("update: scripts/door.lua:7:"), "scripts/door.lua|7");
  EXPECT_EQ(Location("in \"my scripts/a b.lua:3\""), "my scripts/a b.lua|3");
  // The first that exists.
  EXPECT_EQ(Location("x.lua:1: y.lua:2: scripts/door.lua:3"),
            "scripts/door.lua|3");
  for (const char* const message :
       {"", ":", "scripts/door.lua", "scripts/door.lua:", "scripts/door.lua:x",
        "scripts/door.lua:0", "scripts/door.lua:99999999999999", "at 12:30",
        "../secret.lua:1", "other/scripts/door.lua:1"}) {
    EXPECT_EQ(Location(message), "") << message;
  }
}

TEST_F(SourcePanelTest, ShowsTheLineOfAnError) {
  std::string text = "local Door = {}\nfunction Door:on_start()\n";
  for (int i = 3; i <= 200; ++i) text += "  -- " + std::to_string(i) + "\n";
  Write("scripts/door.lua", text + "  error(\"stuck\")\nend\nreturn Door\n");
  const EntityId door = Create("door");
  Run("component.add",
      {{"entity", door.ToString()},
       {"component", "Script"},
       {"fields",
        {{"scripts",
          {{{"script",
             {{"id",
               Run("asset.get",
                   {{"asset", "scripts/door.lua"}})["asset"]["id"]}}}}}}}}});
  Click("Play");
  Frames(3);
  std::string error;
  for (const ImGuiHost::Item& item : ui_.parts().host.items()) {
    if (item.label.find("door.lua:201") != std::string::npos) {
      error = item.label;
    }
  }
  ASSERT_FALSE(error.empty());
  Click(error);
  EXPECT_TRUE(ui_.parts().source.is_open());
  EXPECT_EQ(ui_.parts().source.location().line, 201);
  EXPECT_TRUE(IsShown("  error(\"stuck\")"));
  EXPECT_FALSE(IsShown("local Door = {}"));
  // It follows the file.
  Write("scripts/door.lua", text + "  -- fixed\nend\nreturn Door\n");
  Frames(40);
  EXPECT_TRUE(IsShown("  -- fixed"));
}

}  // namespace
}  // namespace moengine
