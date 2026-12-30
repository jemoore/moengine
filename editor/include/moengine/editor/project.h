// A game project on disk.

#ifndef MOENGINE_EDITOR_PROJECT_H_
#define MOENGINE_EDITOR_PROJECT_H_

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "moengine/core/file_system.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/asset_pipeline.h"
#include "moengine/reflect/references.h"
#include "moengine/runtime/project_settings.h"
#include "moengine/scene/component_registry.h"

namespace moengine {

// The directory of a project, its settings and its imported assets.
class Project {
 public:
  // Fails if there is no valid project.json. Both must outlive the project.
  static StatusOr<std::unique_ptr<Project>> Open(
      const std::filesystem::path& directory,
      const ComponentRegistry& components, Logger& logger);
  Project(const Project&) = delete;
  Project& operator=(const Project&) = delete;

  const FileSystem& files() const { return files_; }
  const ProjectSettings& settings() const { return settings_; }
  // Writes them to project.json. A game that runs keeps those it has.
  Status SetSettings(ProjectSettings settings);
  const AssetPipeline& assets() const { return assets_; }

  // Paths of all scene files, sorted.
  StatusOr<std::vector<std::string>> ListScenes() const;

  // Imports what is new or changed, which can take long the first time. Logs
  // problems that did not exist the last time. See AssetPipeline::Refresh.
  // With a PlayMode, use its function of the same name.
  StatusOr<RefreshReport> RefreshAssets();
  // Of the last refresh.
  const std::vector<AssetProblem>& problems() const { return known_problems_; }

  // The text of a prefab that was imported. See PrefabLibrary::Reader.
  StatusOr<std::string> ReadPrefab(const AssetRef& asset) const;

 private:
  Project(FileSystem files, ProjectSettings settings, Logger& logger);

  const FileSystem files_;
  ProjectSettings settings_;
  Logger& logger_;
  AssetPipeline assets_;
  std::vector<AssetProblem> known_problems_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_PROJECT_H_
