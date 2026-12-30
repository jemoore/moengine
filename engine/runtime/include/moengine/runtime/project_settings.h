// What a project.json file says about a game.

#ifndef MOENGINE_RUNTIME_PROJECT_SETTINGS_H_
#define MOENGINE_RUNTIME_PROJECT_SETTINGS_H_

#include <string>
#include <string_view>

#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/physics/physics_world.h"
#include "moengine/platform/input.h"

namespace moengine {

struct ProjectSettings {
  std::string name = "Game";
  std::string version = "1.0.0";  // Of the game.
  std::string start_scene;        // Such as "scenes/main.scene.json".
  InputMap input;
  Vec3 gravity = Vec3(0, -9.81f, 0);
  PhysicsLayers layers;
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
//                  "no_collision": [["player", "enemy"]] } }
//
// The layer "default" always exists. Fails for unknown fields.
StatusOr<ProjectSettings> ReadProjectSettings(std::string_view text);
StatusOr<std::string> WriteProjectSettings(const ProjectSettings& settings);

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_PROJECT_SETTINGS_H_
