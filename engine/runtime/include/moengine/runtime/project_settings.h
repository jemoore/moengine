// What a project.json file says about a game.

#ifndef MOENGINE_RUNTIME_PROJECT_SETTINGS_H_
#define MOENGINE_RUNTIME_PROJECT_SETTINGS_H_

#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/physics/physics_world.h"
#include "moengine/platform/input.h"
#include "moengine/platform/window.h"

namespace moengine {

// How the window of an exported game begins.
struct WindowSettings {
  // In screen coordinates, which differ from pixels on scaled displays.
  WindowSize size = {1280, 720};
  bool fullscreen = false;
};

// Only for exporting the game.
struct ExportSettings {
  // A PNG file in the project, square and best with 1024 pixels. Empty for
  // none.
  std::string icon;
  // By which macOS tells programs apart, such as "com.example.tetris". Made
  // from the name if empty.
  std::string identifier;
  // Assets and scenes that the export cannot know to be needed, because
  // scripts make up their paths: files, or directories such as "audio/steps".
  std::vector<std::string> always_include;
};

struct ProjectSettings {
  std::string name = "Game";
  std::string version = "1.0.0";  // Of the game.
  std::string start_scene;        // Such as "scenes/main.scene.json".
  InputMap input;
  Vec3 gravity = Vec3(0, -9.81f, 0);
  PhysicsLayers layers;
  WindowSettings window;
  ExportSettings exporting;
};

// The format, of which only "format" and "name" are required:
//
//   { "format": "moengine.project",
//     "name": "Tetris",
//     "version": "1.0.0",
//     "start_scene": "scenes/main.scene.json",
//     "input": { ... },             See ReadInputMap.
//     "physics": { "gravity": [0, -9.81, 0],
//                  "layers": ["player", "enemy"],
//                  "no_collision": [["player", "enemy"]] },
//     "window": { "size": [1280, 720], "fullscreen": false },
//     "export": { "icon": "icon.png",
//                 "identifier": "com.example.tetris",
//                 "always_include": ["audio/steps"] } }
//
// The layer "default" always exists. Fails for unknown fields.
StatusOr<ProjectSettings> ReadProjectSettings(std::string_view text);
StatusOr<std::string> WriteProjectSettings(const ProjectSettings& settings);

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_PROJECT_SETTINGS_H_
