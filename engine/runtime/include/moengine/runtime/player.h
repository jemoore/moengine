// Plays an exported game.

#ifndef MOENGINE_RUNTIME_PLAYER_H_
#define MOENGINE_RUNTIME_PLAYER_H_

#include <filesystem>
#include <string>

#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/runtime/game_package.h"

namespace moengine {

struct PlayerOptions {
  // Both are required.
  const GamePackage* package = nullptr;
  Logger* logger = nullptr;
  // Where the game keeps what it saves. Empty to forget that at the end.
  std::filesystem::path user_directory;
  // See Renderer::Options.
  std::string vulkan_library;
  // How many frames until it ends, or 0 to go on until the player or the game
  // wants to end.
  int frame_limit = 0;
};

// Opens a window and plays until the end. kUnavailable if this computer cannot
// draw the game. A frame limit makes this a test: it fails if the graphics
// driver reports problems.
Status PlayGame(const PlayerOptions& options);

// Plays `frame_limit` frames as fast as possible without window, sound and
// input. Then draws one picture, if this computer can, to find out whether what
// it needs is there. Fails if the game logs an error.
Status TestGame(const PlayerOptions& options);

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_PLAYER_H_
