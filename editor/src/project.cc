#include "moengine/editor/project.h"

#include <algorithm>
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

StatusOr<std::vector<std::string>> Project::ListScenes() const {
  MO_ASSIGN_OR_RETURN(std::vector<std::string> paths, files_.ListFiles(""));
  std::erase_if(paths, [](const std::string& path) {
    return !path.ends_with(".scene.json") || path.starts_with('.') ||
           path.find("/.") != std::string::npos;
  });
  return paths;
}

Status Project::SetSettings(ProjectSettings settings) {
  MO_ASSIGN_OR_RETURN(const std::string text, WriteProjectSettings(settings));
  MO_RETURN_IF_ERROR(files_.WriteFile("project.json", text));
  settings_ = std::move(settings);
  return OkStatus();
}

StatusOr<RefreshReport> Project::RefreshAssets() {
  MO_ASSIGN_OR_RETURN(RefreshReport report, assets_.Refresh());
  for (const AssetProblem& problem : report.problems) {
    if (std::find(known_problems_.begin(), known_problems_.end(), problem) !=
        known_problems_.end()) {
      continue;
    }
    logger_.Log(problem.is_error ? LogLevel::kError : LogLevel::kWarning,
                "assets", problem.message, {{"file", problem.path}});
  }
  known_problems_ = report.problems;
  return report;
}

StatusOr<std::string> Project::ReadPrefab(const AssetRef& asset) const {
  MO_ASSIGN_OR_RETURN(const std::string file, assets_.Load(asset.id));
  return DecodeOriginalFile(file, AssetType::kPrefab);
}

}  // namespace moengine
