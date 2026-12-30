#include <gtest/gtest.h>
#include <imgui.h>

#include <string>

#include "ui_test.h"

namespace moengine {
namespace {

class ProfilerPanelTest : public EditorUiTest {
 protected:
  void SetUp() override {
    EditorUiTest::SetUp();
    ImGui::SetWindowFocus("Profiler");
    Frames(2);
  }
};

TEST_F(ProfilerPanelTest, ShowsWhatTheGameNeeds) {
  EXPECT_FALSE(IsShown("physics"));
  Click("Play");
  // Half a second.
  Frames(30);
  for (const char* const name :
       {"input", "script", "physics", "everything", "longest frame"}) {
    EXPECT_TRUE(IsShown(name)) << name;
  }
  Click("Stop");
  Frames(1);
  EXPECT_FALSE(IsShown("physics"));
}

TEST_F(ProfilerPanelTest, HidesNoErrors) {
  Click("Play");
  ui_.parts().commands.Post("entity.delete", Json::object());
  Frames(1);
  const std::string error = ui_.parts().commands.error();
  EXPECT_FALSE(error.empty());
  Frames(60);
  EXPECT_EQ(ui_.parts().commands.error(), error);
}

}  // namespace
}  // namespace moengine
