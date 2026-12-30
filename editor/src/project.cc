#include "moengine/editor/project.h"

#include <utility>

#include "moengine/assets/cooked_file.h"
#include "moengine/assets/original_file.h"
#include "moengine/editor/engine_importers.h"

namespace moengine {

Project::Project(FileSystem files, ProjectSettings settings, Logger& logger)
    : files_(std::move(files)),
      settings_(std::move(settings)),
      logger_(logger),
      assets_(files_) {}

StatusOr<std::unique_ptr<Project>> Project::Open(
    const std::filesystem::path& directory, const ComponentRegistry& components,
    Logger& logger) {
  MO_ASSIGN_OR_RETURN(FileSystem files, FileSystem::Open(directory));
  MO_ASSIGN_OR_RETURN(const std::string text, files.ReadFile("project.json"));
  StatusOr<ProjectSettings> settings = ReadProjectSettings(text);
  if (!settings.ok()) return settings.status().WithContext("project.json");
  std::unique_ptr<Project> project(
      new Project(std::move(files), *std::move(settings), logger));
  AddEngineImporters(project->assets_, components);
  return project;
}

Status Project::RefreshAssets() {
  MO_ASSIGN_OR_RETURN(const RefreshReport report, assets_.Refresh());
  for (const AssetProblem& problem : report.problems) {
    logger_.Log(problem.is_error ? LogLevel::kError : LogLevel::kWarning,
                "assets", problem.message, {{"file", problem.path}});
  }
  return OkStatus();
}

StatusOr<std::string> Project::ReadPrefab(const AssetRef& asset) const {
  MO_ASSIGN_OR_RETURN(const std::string file, assets_.Load(asset.id));
  return DecodeOriginalFile(file, AssetType::kPrefab);
}

}  // namespace moengine
