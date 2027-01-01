// Makes a game that runs without the editor.

#ifndef MOENGINE_EDITOR_SRC_GAME_EXPORT_H_
#define MOENGINE_EDITOR_SRC_GAME_EXPORT_H_

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/job_system.h"
#include "moengine/core/status.h"
#include "moengine/editor/project.h"
#include "signing.h"

namespace moengine {

// Such as "macos-arm64".
struct ExportPlatform {
  std::string name;
  std::string program_ending;  // Such as ".exe".
  bool is_this = false;        // Whether its programs run here.
};
const std::vector<ExportPlatform>& ExportPlatforms();
// Empty for this computer's. Fails with a list of names if there is no such
// platform.
StatusOr<ExportPlatform> FindExportPlatform(std::string_view name);

// The platforms for which `templates` has a player.
//
// A template is a directory named like its platform, with a player that was
// built for it, what else the player needs, and a file template.json. It must
// come from the same version of the engine.
std::vector<std::string> AvailableTemplates(
    const std::filesystem::path& templates);

struct ExportOptions {
  // These must be set.
  const Project* project = nullptr;
  JobSystem* jobs = nullptr;
  std::filesystem::path templates;
  ExportPlatform platform;
  // Gets a directory named like the platform, which replaces that of the last
  // export.
  std::filesystem::path directory;
  // Runs the game before replacing the last export, if this is its platform.
  bool test = true;
  // For macOS and Windows, see signing.h. Nothing if empty.
  std::string certificate;
  std::string notary_profile;
  RunTool run_tool = RunSystemTool;
};

struct ExportedGame {
  std::filesystem::path program;  // What the player starts.
  std::filesystem::path archive;  // For distribution.
  uint64_t archive_bytes = 0;
  std::vector<std::string> scenes;
  size_t asset_count = 0;
  std::vector<std::string> left_out;  // See GameFiles.
  std::vector<std::string> warnings;
  bool was_tested = false;
};

// If it fails, the last export is still there. Does not look for mistakes in
// the project, see ValidateProject.
StatusOr<ExportedGame> ExportGame(const ExportOptions& options);

// Moves the exported game `from` to `to`, in place of an earlier export. Keeps
// that one if this fails, and never replaces anything else.
Status ReplaceExport(const std::filesystem::path& from,
                     const std::filesystem::path& to);

struct ExportTest {
  bool passed = false;
  std::vector<std::string> errors;
  std::vector<std::string> warnings;
};
// Runs the exported game in `directory` for `frames` frames, without a window.
// Fails if there is none for this computer.
StatusOr<ExportTest> TestExportedGame(const std::filesystem::path& directory,
                                      int frames,
                                      std::chrono::milliseconds time_limit);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_GAME_EXPORT_H_
