#include "moengine/runtime/project_settings.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <string>

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;

constexpr const char* kComplete = R"({
  "format": "moengine.project", "name": "Tetris", "version": "2.1",
  "start_scene": "scenes/main.scene.json",
  "input": {"actions": {"jump": ["Space"]}},
  "physics": {"gravity": [0, -5, 1], "layers": ["player", "enemy"],
              "no_collision": [["player", "enemy"], ["enemy", "enemy"]]},
  "window": {"size": [800, 600], "fullscreen": true},
  "export": {"icon": "icon.png", "identifier": "com.example.tetris",
             "always_include": ["audio"]}})";

TEST(ProjectSettingsTest, ReadsWhatWasWritten) {
  ProjectSettings settings = ReadProjectSettings(kComplete).value();
  for (int i = 0; i < 2; ++i) {
    EXPECT_EQ(settings.name, "Tetris");
    EXPECT_EQ(settings.version, "2.1");
    EXPECT_EQ(settings.start_scene, "scenes/main.scene.json");
    EXPECT_EQ(settings.input.actions.at("jump")[0], Button::kSpace);
    EXPECT_EQ(settings.gravity, Vec3(0, -5, 1));
    EXPECT_THAT(settings.layers.names(),
                ElementsAre("default", "player", "enemy"));
    EXPECT_TRUE(settings.layers.Collide(0, 1));
    EXPECT_TRUE(settings.layers.Collide(1, 1));
    EXPECT_FALSE(settings.layers.Collide(1, 2));
    EXPECT_FALSE(settings.layers.Collide(2, 2));
    EXPECT_EQ(settings.window.size, (WindowSize{800, 600}));
    EXPECT_TRUE(settings.window.fullscreen);
    EXPECT_EQ(settings.exporting.icon, "icon.png");
    EXPECT_EQ(settings.exporting.identifier, "com.example.tetris");
    EXPECT_THAT(settings.exporting.always_include, ElementsAre("audio"));
    settings = ReadProjectSettings(*WriteProjectSettings(settings)).value();
  }
}

TEST(ProjectSettingsTest, MostIsOptional) {
  const auto settings =
      ReadProjectSettings(R"({"format": "moengine.project", "name": "A"})");
  ASSERT_EQ(settings.status(), OkStatus());
  EXPECT_EQ(settings->version, "1.0.0");
  EXPECT_FLOAT_EQ(settings->gravity.y, -9.81f);
}

TEST(ProjectSettingsTest, ReportsMistakes) {
  const auto message_for = [](const std::string& fields) {
    return ReadProjectSettings(R"({"format": "moengine.project", )" + fields +
                               "}")
        .status()
        .message();
  };
  EXPECT_FALSE(ReadProjectSettings("").ok());
  EXPECT_FALSE(ReadProjectSettings("[]").ok());
  EXPECT_THAT(ReadProjectSettings(R"({"name": "A"})").status().message(),
              HasSubstr("format"));
  EXPECT_THAT(message_for(R"("version": "1")"), HasSubstr("name"));
  EXPECT_THAT(message_for(R"("name": 1)"), HasSubstr("must be a string"));
  EXPECT_THAT(message_for(R"("name": "A", "verson": "1")"),
              HasSubstr("did you mean \"version\"?"));
  EXPECT_THAT(message_for(R"("name": "A", "input": {"x": 1})"),
              HasSubstr("input"));
  for (const char* const physics :
       {"1", R"({"gravity": 1})", R"({"gravity": [0, 1]})",
        R"({"gravity": [0, 1, "a"]})", R"({"gravity": [0, 1e300, 0]})",
        R"({"layers": 1})", R"({"layers": [1]})", R"({"layers": ["a", "a"]})",
        R"({"no_collision": 1})", R"({"no_collision": [["default"]]})",
        R"({"no_collision": [["default", 1]]})",
        R"({"no_collision": [["default", "a"]]})", R"({"grav": 1})"}) {
    EXPECT_THAT(
        message_for(std::string(R"("name": "A", "physics": )") + physics),
        HasSubstr("physics"))
        << physics;
  }
  for (const char* const window :
       {"1", R"({"size": 1})", R"({"size": [800]})", R"({"size": [800, 1]})",
        R"({"size": [800, 99999]})", R"({"size": [800, 600.5]})",
        R"({"fullscreen": 1})", R"({"width": 1})"}) {
    EXPECT_THAT(message_for(std::string(R"("name": "A", "window": )") + window),
                HasSubstr("window"))
        << window;
  }
  for (const char* const exporting :
       {"1", R"({"icon": 1})", R"({"identifier": "tetris"})",
        R"({"identifier": "a..b"})", R"({"identifier": ".a.b"})",
        R"({"identifier": "com.my_game"})", R"({"always_include": "a"})",
        R"({"always_include": [1]})", R"({"always_include": [""]})"}) {
    EXPECT_THAT(
        message_for(std::string(R"("name": "A", "export": )") + exporting),
        HasSubstr("export"))
        << exporting;
  }
}

}  // namespace
}  // namespace moengine
