// The functions of scripts that need more than a scene.

#ifndef MOENGINE_RUNTIME_SRC_GAME_FUNCTIONS_H_
#define MOENGINE_RUNTIME_SRC_GAME_FUNCTIONS_H_

#include <functional>
#include <random>
#include <string>

#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/platform/input.h"
#include "moengine/runtime/asset_store.h"
#include "moengine/runtime/audio_system.h"
#include "moengine/runtime/engine.h"
#include "moengine/runtime/game.h"
#include "moengine/runtime/physics_system.h"
#include "moengine/runtime/save_data.h"
#include "moengine/runtime/ui_system.h"
#include "moengine/script/function_registry.h"
#include "moengine/script/script_runner.h"

namespace moengine {

// This and everything in it must outlive the registry. None of the pointers is
// null.
struct GameParts {
  Logger* logger;
  Engine* engine;
  Input* input;
  PhysicsSystem* physics;
  AudioMixer* mixer;
  AudioSystem* audio;
  UiSystem* ui;
  AssetStore* assets;
  SaveData* save;
  ScriptRunner* scripts;
  GameWindow window;
  std::string version;  // Of the game.

  std::function<Status(const std::string& path)> load_scene;
  std::function<std::string()> current_scene;  // Its path, or empty.
  std::function<void()> quit;
};

// `Physics`, and what bodies and characters have beyond their fields.
void RegisterPhysicsFunctions(FunctionRegistry& f, const GameParts& game);
// `Input`, `Audio`, `Ui`, and what audio sources and cameras have beyond their
// fields.
void RegisterDeviceFunctions(FunctionRegistry& f, const GameParts& game);
// `Time`, `Random`, `Save`, `Log`, `Assets`, `App` and the rest of `Scene`.
// `random` must outlive the registry too.
void RegisterProgramFunctions(FunctionRegistry& f, const GameParts& game,
                              std::mt19937_64& random);

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_SRC_GAME_FUNCTIONS_H_
