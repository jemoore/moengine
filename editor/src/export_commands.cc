#include "export_commands.h"

#include <algorithm>
#include <chrono>
#include <string>
#include <utility>
#include <vector>

#include "game_export.h"
#include "moengine/core/file_system.h"
#include "moengine/core/status.h"
#include "moengine/editor/editor_session.h"
#include "project_commands.h"

namespace moengine {
namespace {

constexpr const char* kDefaultDirectory = "export";

struct ExportPlatformEntry {
  std::string platform;
  bool is_available = false;
  bool is_this_computer = false;
};
struct ExportPlatformList {
  std::vector<ExportPlatformEntry> platforms;
};
struct ExportRequest {
  std::string platform;
  std::string directory = kDefaultDirectory;
  bool test = true;
  std::string certificate;
  std::string notary_profile;
};
struct ExportReport {
  std::string platform;
  std::string program;
  std::string archive;
  float archive_megabytes = 0;
  bool was_tested = false;
  std::vector<std::string> scenes;
  int asset_count = 0;
  std::vector<std::string> left_out;
  std::vector<std::string> warnings;
};
struct ExportTestRequest {
  std::string directory = kDefaultDirectory;
  int frames = 120;
};
struct ExportTestReport {
  bool passed = false;
  std::vector<std::string> errors;
  std::vector<std::string> warnings;
};

StatusOr<std::filesystem::path> OutputDirectory(const Project& project,
                                                const std::string& text,
                                                bool allow_outside_files) {
  std::filesystem::path path = PathFromUtf8(text);
  if (path.is_absolute()) {
    if (allow_outside_files) return path;
    return Status(StatusCode::kPermissionDenied,
                  "this editor may only write to directories in the project; "
                  "use a relative path");
  }
  MO_ASSIGN_OR_RETURN(const std::string normal, NormalizeVirtualPath(text));
  // Everything below it may be replaced.
  if (normal.empty()) {
    return Status(StatusCode::kInvalidArgument,
                  "`directory` must not be the project itself");
  }
  return project.files().Resolve(normal);
}

Status CheckProject(const Project& project, EditorSession& session,
                    const TypeRegistry& types,
                    std::vector<std::string>& warnings) {
  if (session.is_modified()) {
    return Status(StatusCode::kFailedPrecondition,
                  "the open scene has changes that are not saved; use "
                  "scene.save first");
  }
  MO_ASSIGN_OR_RETURN(const Validation validation,
                      ValidateProject(project, session, types));
  std::string errors;
  for (const ProjectIssue& issue : validation.issues) {
    const std::string line = issue.file + ": " + issue.message;
    if (issue.is_error) {
      errors += "\n  " + line;
    } else {
      warnings.push_back(line);
    }
  }
  if (errors.empty()) return OkStatus();
  return Status(StatusCode::kFailedPrecondition,
                "the project has errors:" + errors);
}

void RegisterTypes(TypeRegistry& types) {
  types.Struct<ExportPlatformEntry>("ExportPlatformEntry")
      .Field("platform", &ExportPlatformEntry::platform)
      .Field("is_available", &ExportPlatformEntry::is_available)
      .Doc("Whether this editor has what it needs to export for it.")
      .Field("is_this_computer", &ExportPlatformEntry::is_this_computer);
  types.Struct<ExportPlatformList>("ExportPlatformList")
      .Field("platforms", &ExportPlatformList::platforms);
  types.Struct<ExportRequest>("ExportRequest")
      .Field("platform", &ExportRequest::platform)
      .Doc("See export.platforms. This computer's if empty.")
      .Field("directory", &ExportRequest::directory)
      .Doc(
          "Absolute, or relative to the project. Gets a directory named like "
          "the platform, which replaces that of the last export.")
      .Field("test", &ExportRequest::test)
      .Doc(
          "Runs the exported game for 2 seconds without a window, if it is for "
          "this computer. If that fails, nothing is exported.")
      .Field("certificate", &ExportRequest::certificate)
      .Doc(
          "Signs the game, so that systems do not warn of it. On a Mac, the "
          "name of a certificate in the keychain, such as \"Developer ID "
          "Application: Name (TEAM)\". On Windows, the thumbprint of an "
          "installed certificate. Only for games for this computer's system.")
      .Field("notary_profile", &ExportRequest::notary_profile)
      .Doc(
          "Also lets Apple check the game, which takes minutes. The name under "
          "which \"xcrun notarytool store-credentials\" has stored the "
          "credentials.");
  types.Struct<ExportReport>("ExportReport")
      .Field("platform", &ExportReport::platform)
      .Field("program", &ExportReport::program)
      .Doc("What the player starts. It needs the files beside it.")
      .Field("archive", &ExportReport::archive)
      .Doc("The same as one file, to give to others.")
      .Field("archive_megabytes", &ExportReport::archive_megabytes)
      .Field("was_tested", &ExportReport::was_tested)
      .Field("scenes", &ExportReport::scenes)
      .Field("asset_count", &ExportReport::asset_count)
      .Field("left_out", &ExportReport::left_out)
      .Doc(
          "Scenes and assets that nothing seems to use. If a script does, "
          "because it makes up their paths, add them to \"always_include\" "
          "with project.set_settings.")
      .Field("warnings", &ExportReport::warnings);
  types.Struct<ExportTestRequest>("ExportTestRequest")
      .Field("directory", &ExportTestRequest::directory)
      .Doc("As for export.run.")
      .Field("frames", &ExportTestRequest::frames)
      .Doc("There are 60 in a second.")
      .Range(1, 36'000);
  types.Struct<ExportTestReport>("ExportTestReport")
      .Field("passed", &ExportTestReport::passed)
      .Field("errors", &ExportTestReport::errors)
      .Field("warnings", &ExportTestReport::warnings);
}

}  // namespace

void RegisterExportCommands(CommandRegistry& registry,
                            const std::unique_ptr<Project>& project,
                            const ExportCommandOptions& options) {
  TypeRegistry& types = registry.types();
  RegisterTypes(types);
  registry.Add<NoParameters, ExportPlatformList>(
      "export.platforms", CommandKind::kRead,
      "Lists the platforms for which games can be exported.",
      [templates = options.templates](const EditorSession&, const NoParameters&)
          -> StatusOr<ExportPlatformList> {
        const std::vector<std::string> available =
            AvailableTemplates(templates);
        ExportPlatformList list;
        for (const ExportPlatform& platform : ExportPlatforms()) {
          list.platforms.push_back(
              {.platform = platform.name,
               .is_available = std::ranges::find(available, platform.name) !=
                               available.end(),
               .is_this_computer = platform.is_this});
        }
        return list;
      });
  registry.Add<ExportRequest, ExportReport>(
      "export.run", CommandKind::kAction,
      "Makes a game that runs without the editor, with the scenes and assets "
      "that it needs. Fails if the project has errors, see project.validate. "
      "The name, version, window, icon and more come from "
      "project.set_settings.",
      [&project, &types, options = ExportCommandOptions(options)](
          EditorSession& session,
          const ExportRequest& request) -> StatusOr<ExportReport> {
        MO_ASSIGN_OR_RETURN(const ExportPlatform platform,
                            FindExportPlatform(request.platform));
        MO_ASSIGN_OR_RETURN(const std::filesystem::path directory,
                            OutputDirectory(*project, request.directory,
                                            options.allow_outside_files));
        ExportReport report{.platform = platform.name};
        MO_RETURN_IF_ERROR(
            CheckProject(*project, session, types, report.warnings));
        MO_ASSIGN_OR_RETURN(
            ExportedGame game,
            ExportGame({.project = project.get(),
                        .jobs = options.jobs,
                        .templates = options.templates,
                        .platform = platform,
                        .directory = directory,
                        .test = request.test,
                        .certificate = request.certificate,
                        .notary_profile = request.notary_profile}));
        report.program = Utf8FromPath(game.program);
        report.archive = Utf8FromPath(game.archive);
        report.archive_megabytes =
            static_cast<float>(static_cast<double>(game.archive_bytes) / 1e6);
        report.was_tested = game.was_tested;
        report.scenes = std::move(game.scenes);
        report.asset_count = static_cast<int>(game.asset_count);
        report.left_out = std::move(game.left_out);
        report.warnings.insert(report.warnings.end(), game.warnings.begin(),
                               game.warnings.end());
        return report;
      });
  registry.Add<ExportTestRequest, ExportTestReport>(
      "export.smoke_test", CommandKind::kRead,
      "Runs the game that was last exported for this computer, without a "
      "window, and reports its errors. It starts at the beginning and gets no "
      "input.",
      [&project, options = ExportCommandOptions(options)](
          const EditorSession&,
          const ExportTestRequest& request) -> StatusOr<ExportTestReport> {
        MO_ASSIGN_OR_RETURN(const std::filesystem::path directory,
                            OutputDirectory(*project, request.directory,
                                            options.allow_outside_files));
        MO_ASSIGN_OR_RETURN(const ExportPlatform platform,
                            FindExportPlatform(""));
        MO_ASSIGN_OR_RETURN(
            ExportTest test,
            TestExportedGame(directory / platform.name, request.frames,
                             std::chrono::minutes(5)));
        return ExportTestReport{.passed = test.passed,
                                .errors = std::move(test.errors),
                                .warnings = std::move(test.warnings)};
      });
}

}  // namespace moengine
