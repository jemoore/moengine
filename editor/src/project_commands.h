// Commands for the settings of a project, and to find mistakes in it.

#ifndef MOENGINE_EDITOR_SRC_PROJECT_COMMANDS_H_
#define MOENGINE_EDITOR_SRC_PROJECT_COMMANDS_H_

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "moengine/core/status.h"
#include "moengine/editor/command_registry.h"
#include "moengine/editor/editor_session.h"
#include "moengine/editor/project.h"
#include "moengine/reflect/type_registry.h"
#include "moengine/scene/component_registry.h"

namespace moengine {

struct ProjectIssue {
  std::string file;
  bool is_error = false;
  std::string message;
};
struct Validation {
  bool is_valid = false;
  std::vector<ProjectIssue> issues;
};
// Imports what has changed, and looks for mistakes in all files. `types` has
// those of materials.
StatusOr<Validation> ValidateProject(const Project& project,
                                     EditorSession& session,
                                     const TypeRegistry& types);

// Writes the files of a new project with a scene that has a camera and light.
// `directory` must be empty or not exist.
Status WriteNewProject(const std::filesystem::path& directory,
                       const std::string& name,
                       const ComponentRegistry& components);

// project.get_settings, project.set_settings and project.validate, after
// RegisterAssetCommands. See there for `project`.
void RegisterSettingsCommands(CommandRegistry& registry,
                              const std::unique_ptr<Project>& project);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_PROJECT_COMMANDS_H_
