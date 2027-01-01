#include "moengine/editor/editor.h"

#include <mutex>
#include <shared_mutex>
#include <utility>
#include <vector>

#include "asset_files.h"
#include "export_commands.h"
#include "moengine/core/check.h"
#include "moengine/core/file_system.h"
#include "moengine/editor/asset_commands.h"
#include "moengine/editor/engine_commands.h"
#include "moengine/editor/play_commands.h"
#include "moengine/editor/scene_commands.h"
#include "moengine/runtime/game.h"
#include "project_commands.h"

namespace moengine {
namespace {

struct ProjectCreateRequest {
  std::string directory;
  std::string name;
  bool discard_changes = false;
};
struct ProjectOpenRequest {
  std::string directory;
  bool discard_changes = false;
};
struct ProjectOpened {
  std::string directory;
  std::string name;
  std::string scene;
  std::vector<std::string> scenes;
  std::vector<std::string> warnings;
};

StatusOr<std::filesystem::path> AbsolutePath(const std::string& text) {
  std::filesystem::path path = PathFromUtf8(text);
  if (!path.is_absolute()) {
    return Status(StatusCode::kInvalidArgument,
                  "`directory` must be an absolute path");
  }
  return path;
}

}  // namespace

Editor::Editor(Options options) : options_(std::move(options)) {
  MO_CHECK(options_.logger && options_.log && options_.jobs,
           "an editor needs a logger, its history and a job system");
  RegisterEngineComponents(components_);
  RegisterEngineCommands(commands_, components_);
  RegisterSceneCommands(commands_);
  RegisterEditCommands(commands_);
  RegisterPlayCommands(commands_, play_, *options_.log);
  RegisterViewCommands(commands_, play_);
  RegisterScriptCommands(commands_, project_);
  RegisterAssetCommands(commands_, project_,
                        {.allow_outside_files = options_.allow_outside_files,
                         .download = options_.download});
  RegisterPrefabCommands(commands_, project_);
  RegisterSettingsCommands(commands_, project_);
  RegisterTestCommands(
      commands_, project_, *options_.log, options_.test_time_limit,
      [this] { return CreatePlayMode(/*is_for_tests=*/true); });
  RegisterExportCommands(commands_, project_,
                         {.jobs = options_.jobs,
                          .templates = options_.templates,
                          .allow_outside_files = options_.allow_outside_files});
  RegisterProjectCommands();
}

Status Editor::OpenProject(const std::filesystem::path& directory) {
  MO_ASSIGN_OR_RETURN(std::unique_ptr<Project> project,
                      Project::Open(directory, components_, *options_.logger));
  if (session_) session_->DropRecoveryCopy();
  // In this order, because each uses the one after it.
  session_.reset();
  play_.reset();
  {
    const std::unique_lock lock(project_mutex_);
    project_ = std::move(project);
  }
  if (renderer_) {
    // A copy of a project has the same IDs for different files.
    std::vector<AssetId> assets;
    for (const AssetInfo* const asset : project_->assets().List()) {
      assets.push_back(asset->id);
    }
    renderer_->ReloadAssets(assets);
  }
  play_ = CreatePlayMode(/*is_for_tests=*/false);
  session_ = std::make_unique<EditorSession>(EditorSession::Options{
      .files = project_->files(),
      .components = &components_,
      .read_prefab =
          [this](const AssetRef& asset) { return project_->ReadPrefab(asset); },
      .refresh_assets = [this] { return play_->RefreshAssets(); },
      .find_asset =
          [this](std::string_view path) {
            return FindAsset(*project_, path);
          }});
  if (options_.on_open) options_.on_open(*project_);
  return OkStatus();
}

void Editor::UseRenderer(Renderer& renderer) {
  MO_CHECK(!project_, "a project is open already");
  renderer_ = &renderer;
}

StatusOr<std::string> Editor::LoadAsset(const AssetId& id) const {
  const std::shared_lock lock(project_mutex_);
  if (!project_) {
    return Status(StatusCode::kFailedPrecondition, "no project is open");
  }
  return project_->assets().Load(id);
}

void Editor::Update(std::chrono::nanoseconds real_delta) {
  if (play_) play_->Update(real_delta);
  SaveRecoveryCopyIfDue();
}

void Editor::SaveRecoveryCopyIfDue() {
  const auto now = std::chrono::steady_clock::now();
  if (!session_ || !session_->is_modified() ||
      now - last_recovery_copy_ < options_.recovery_interval) {
    return;
  }
  last_recovery_copy_ = now;
  const Status status = session_->SaveRecoveryCopy();
  if (!status.ok() && !reported_recovery_) {
    options_.logger->Warning(
        "editor", "cannot keep a copy of changes that are not saved: " +
                      status.ToString());
  }
  reported_recovery_ = !status.ok();
}

void Editor::SendInput(const InputEvent& event) {
  if (!play_ || !play_->game()) return;
  const Status status = play_->game()->input().Handle(event);
  // Only events for actions and axes can fail, by name.
  if (!status.ok()) options_.logger->Error("play", status.ToString());
}

std::unique_ptr<PlayMode> Editor::CreatePlayMode(bool is_for_tests) const {
  return std::make_unique<PlayMode>(PlayMode::Options{
      .project = project_.get(),
      .components = &components_,
      .logger = options_.logger,
      .jobs = options_.jobs,
      .create_renderer = options_.create_renderer,
      .renderer = renderer_,
      .interactive = options_.interactive && !is_for_tests,
      .open_audio_device = options_.open_audio_device && !is_for_tests});
}

StatusOr<Json> Editor::Run(std::string_view command, const Json& parameters,
                           std::string_view author) {
  MO_ASSIGN_OR_RETURN(const Command* const found, commands_.Find(command));
  if (found->run_global) return found->run_global(parameters);
  if (!session_) {
    return Status(StatusCode::kFailedPrecondition,
                  "no project is open; use project.create or project.open");
  }
  StatusOr<Json> result = commands_.Run(*session_, command, parameters, author);
  SaveRecoveryCopyIfDue();
  return result;
}

Status Editor::CheckDiscard(bool discard_changes) const {
  if (discard_changes || !session_ || !session_->is_modified()) {
    return OkStatus();
  }
  return Status(StatusCode::kFailedPrecondition,
                "the open scene has changes that are not saved; use scene.save "
                "first, or set discard_changes");
}

StatusOr<std::vector<std::string>> Editor::OpenWithScene(
    const std::filesystem::path& directory) {
  MO_RETURN_IF_ERROR(OpenProject(directory));
  const std::string& scene = project_->settings().start_scene;
  if (scene.empty()) return std::vector<std::string>();
  StatusOr<std::vector<std::string>> warnings = session_->OpenScene(scene);
  if (warnings.ok()) return warnings;
  // The project is still of use, not least to correct this.
  return std::vector<std::string>{"the start scene could not be opened: " +
                                  warnings.status().ToString()};
}

void Editor::RegisterProjectCommands() {
  TypeRegistry& types = commands_.types();
  types.Struct<ProjectCreateRequest>("ProjectCreateRequest")
      .Field("directory", &ProjectCreateRequest::directory)
      .Doc("An absolute path. The directory must be empty or not exist.")
      .Required()
      .Field("name", &ProjectCreateRequest::name)
      .Doc("Of the game.")
      .Required()
      .Field("discard_changes", &ProjectCreateRequest::discard_changes)
      .Doc("Allows losing changes to the open scene.");
  types.Struct<ProjectOpenRequest>("ProjectOpenRequest")
      .Field("directory", &ProjectOpenRequest::directory)
      .Doc("An absolute path. It has a file project.json.")
      .Required()
      .Field("discard_changes", &ProjectOpenRequest::discard_changes)
      .Doc("Allows losing changes to the open scene.");
  types.Struct<ProjectOpened>("ProjectOpened")
      .Field("directory", &ProjectOpened::directory)
      .Field("name", &ProjectOpened::name)
      .Field("scene", &ProjectOpened::scene)
      .Doc("Which scene is open now. Empty for none.")
      .Field("scenes", &ProjectOpened::scenes)
      .Doc("All scene files.")
      .Field("warnings", &ProjectOpened::warnings);

  const auto check_allowed = [this]() -> Status {
    if (options_.allow_outside_files) return OkStatus();
    return Status(StatusCode::kPermissionDenied,
                  "this editor was started for one project only");
  };
  const auto open =
      [this](
          const std::filesystem::path& directory) -> StatusOr<ProjectOpened> {
    ProjectOpened result;
    MO_ASSIGN_OR_RETURN(result.warnings, OpenWithScene(directory));
    result.directory = Utf8FromPath(project_->files().root());
    result.name = project_->settings().name;
    result.scene = session_->scene_path();
    MO_ASSIGN_OR_RETURN(result.scenes, project_->ListScenes());
    return result;
  };
  commands_.AddGlobal<ProjectCreateRequest, ProjectOpened>(
      "project.create", CommandKind::kAction,
      "Creates a project and opens it, with a scene that has a camera, sky and "
      "sun.",
      [this, check_allowed,
       open](const ProjectCreateRequest& request) -> StatusOr<ProjectOpened> {
        MO_RETURN_IF_ERROR(check_allowed());
        MO_ASSIGN_OR_RETURN(const std::filesystem::path directory,
                            AbsolutePath(request.directory));
        MO_RETURN_IF_ERROR(CheckDiscard(request.discard_changes));
        MO_RETURN_IF_ERROR(
            WriteNewProject(directory, request.name, components_));
        return open(directory);
      });
  commands_.AddGlobal<ProjectOpenRequest, ProjectOpened>(
      "project.open", CommandKind::kAction,
      "Opens a project and its start scene, and closes the current one.",
      [this, check_allowed,
       open](const ProjectOpenRequest& request) -> StatusOr<ProjectOpened> {
        MO_RETURN_IF_ERROR(check_allowed());
        MO_RETURN_IF_ERROR(CheckDiscard(request.discard_changes));
        MO_ASSIGN_OR_RETURN(const std::filesystem::path directory,
                            AbsolutePath(request.directory));
        return open(directory);
      });
}

}  // namespace moengine
