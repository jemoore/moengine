// Commands that make games for players.

#ifndef MOENGINE_EDITOR_SRC_EXPORT_COMMANDS_H_
#define MOENGINE_EDITOR_SRC_EXPORT_COMMANDS_H_

#include <filesystem>
#include <memory>

#include "moengine/core/job_system.h"
#include "moengine/editor/command_registry.h"
#include "moengine/editor/project.h"

namespace moengine {

struct ExportCommandOptions {
  JobSystem* jobs = nullptr;
  std::filesystem::path templates;
  // Whether games may be written to directories outside the project.
  bool allow_outside_files = true;
};

// export.*, after RegisterAssetCommands. See there for `project`.
void RegisterExportCommands(CommandRegistry& registry,
                            const std::unique_ptr<Project>& project,
                            const ExportCommandOptions& options);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_EXPORT_COMMANDS_H_
