// The editor: a window for people, MCP for agents, and single commands for
// scripts.

#include <charconv>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "editor_window.h"
#include "moengine/core/file_system.h"
#include "moengine/core/job_system.h"
#include "moengine/core/json.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/editor.h"
#include "moengine/editor/http.h"
#include "moengine/editor/log_history.h"
#include "moengine/editor/mcp_endpoint.h"
#include "moengine/editor/mcp_server.h"
#include "moengine/editor/project.h"
#include "moengine/platform/crash_reporter.h"
#include "moengine/platform/executable.h"
#include "moengine/renderer/renderer.h"
#include "protocol_output.h"

namespace moengine {
namespace {

constexpr std::string_view kUsage = R"(Usage:
  moengine-editor [--project DIRECTORY]
      Opens the editor in a window.
  moengine-editor --headless --mcp [--project DIRECTORY]
      Lets an AI agent control the editor. Speaks the Model Context Protocol on
      the standard input and output.
  moengine-editor --mcp-attach
      The same with the editor whose window is open, so that a person and an
      agent work on the same scene.
  moengine-editor run COMMAND [--project DIRECTORY] [--scene PATH] [--json PARAMETERS]
      Runs one command and prints its result. With --scene, opens that scene
      first, and saves it if the command changes it.
  moengine-editor export [--project DIRECTORY] [--platform NAME] [--out DIRECTORY]
      Makes a game that runs without the editor, for windows-x64, linux-x64 or
      macos-arm64.
The project is the current directory by default, if it has a project.json.
Otherwise, project.create and project.open are the way to get one. With
--no-outside-files, commands cannot open other projects or import files from
elsewhere. Only environment.fetch_polyhaven uses the network, and not with
--no-network. With --endpoint NAME, a window and --mcp-attach find each other
by another name, for more than one window.
)";

struct Arguments {
  std::string project;  // Empty if not given.
  std::string command;  // For "run".
  std::string scene;
  std::string json = "{}";
  bool is_export = false;
  std::string platform;  // For "export".
  std::string out;
  int frames = 0;  // For tests: how many until the window closes.
  bool headless = false;
  std::string endpoint = kDefaultMcpEndpoint;
  bool mcp = false;
  bool attach = false;
  bool no_outside_files = false;
  bool no_network = false;
};

StatusOr<Arguments> ParseArguments(const std::vector<std::string>& texts) {
  const auto invalid = [](const std::string& message) {
    return Status(StatusCode::kInvalidArgument, message);
  };
  Arguments arguments;
  for (size_t i = 0; i < texts.size(); ++i) {
    const std::string& text = texts[i];
    if (text == "--headless") {
      arguments.headless = true;
      continue;
    }
    if (text == "--no-outside-files") {
      arguments.no_outside_files = true;
      continue;
    }
    if (text == "--no-network") {
      arguments.no_network = true;
      continue;
    }
    if (text == "export" && i == 0) {
      arguments.is_export = true;
      continue;
    }
    if (text == "--mcp") {
      arguments.mcp = true;
      continue;
    }
    if (text == "--mcp-attach") {
      arguments.attach = true;
      continue;
    }
    if (text == "--frames" && i + 1 < texts.size()) {
      const std::string& number = texts[++i];
      const auto [end, error] = std::from_chars(
          number.data(), number.data() + number.size(), arguments.frames);
      if (error != std::errc() || end != number.data() + number.size() ||
          arguments.frames <= 0) {
        return invalid("--frames needs a positive number");
      }
      continue;
    }
    std::string* const value = text == "--project"       ? &arguments.project
                               : text == "--scene"       ? &arguments.scene
                               : text == "--json"        ? &arguments.json
                               : text == "--endpoint"    ? &arguments.endpoint
                               : text == "--platform"    ? &arguments.platform
                               : text == "--out"         ? &arguments.out
                               : text == "run" && i == 0 ? &arguments.command
                                                         : nullptr;
    if (!value) return invalid("unknown argument \"" + text + "\"");
    if (++i == texts.size()) return invalid(text + " needs a value");
    *value = texts[i];
  }
  if (!arguments.is_export &&
      (!arguments.platform.empty() || !arguments.out.empty())) {
    return invalid("--platform and --out are for \"export\"");
  }
  if (arguments.is_export) {
    if (!arguments.scene.empty() || arguments.json != "{}") {
      return invalid("--scene and --json are for \"run\"");
    }
    arguments.command = "export.run";
    Json parameters = {{"platform", arguments.platform}};
    if (!arguments.out.empty()) {
      // People mean the directory they are in, and not that of the project.
      std::error_code error;
      const std::filesystem::path out =
          std::filesystem::absolute(PathFromUtf8(arguments.out), error);
      if (error) return invalid("--out: " + error.message());
      parameters["directory"] = Utf8FromPath(out);
    }
    arguments.json = parameters.dump();
  }
  const bool is_run = !arguments.command.empty();
  if (arguments.mcp != arguments.headless || (is_run && arguments.mcp)) {
    return invalid(
        "use \"run\", or \"--headless --mcp\", or neither for a window");
  }
  if (arguments.attach &&
      (is_run || arguments.mcp || arguments.frames > 0 ||
       !arguments.project.empty() || arguments.no_outside_files ||
       arguments.no_network)) {
    return invalid("--mcp-attach only goes together with --endpoint");
  }
  if (arguments.endpoint != kDefaultMcpEndpoint && (is_run || arguments.mcp)) {
    return invalid("--endpoint is for the window and --mcp-attach");
  }
  if (arguments.frames > 0 && (is_run || arguments.mcp)) {
    return invalid("--frames is for the window");
  }
  if (!is_run && (!arguments.scene.empty() || arguments.json != "{}")) {
    return invalid("--scene and --json are for \"run\"");
  }
  return arguments;
}

Status RunCommand(Editor& editor, const Arguments& arguments) {
  constexpr std::string_view kAuthor = "command line";
  StatusOr<Json> parameters = ParseJson(arguments.json);
  if (!parameters.ok()) return parameters.status().WithContext("--json");
  if (!arguments.scene.empty()) {
    MO_RETURN_IF_ERROR(
        editor.Run("scene.open", {{"path", arguments.scene}}, kAuthor)
            .status());
  }
  MO_ASSIGN_OR_RETURN(const Json result,
                      editor.Run(arguments.command, *parameters, kAuthor));
  if (!arguments.scene.empty() && editor.session()->is_modified()) {
    MO_RETURN_IF_ERROR(editor.session()->SaveScene("", /*overwrite=*/false));
  }
  MO_ASSIGN_OR_RETURN(const std::string text,
                      WriteJson(result, JsonStyle::kPretty));
  std::cout << text;
  return OkStatus();
}

// A scene with mistakes does not keep anyone from the rest of the project.
Status OpenFirstScene(Editor& editor, Logger& logger) {
  if (!editor.project()) return OkStatus();
  const std::string& scene = editor.project()->settings().start_scene;
  if (scene.empty()) return OkStatus();
  const StatusOr<Json> opened =
      editor.Run("scene.open", {{"path", scene}}, "person");
  if (!opened.ok()) {
    logger.Error("editor", opened.status().ToString());
    return OkStatus();
  }
  for (const Json& warning : (*opened)["warnings"]) {
    logger.Warning("editor", warning.get<std::string>());
  }
  return OkStatus();
}

// The Vulkan library that came with this program, or empty for the system's.
std::string VulkanLibrary() {
#ifdef __APPLE__
  const StatusOr<std::filesystem::path> directory = ExecutableDirectory();
  if (directory.ok()) return (*directory / "libMoltenVK.dylib").string();
#endif
  return "";
}

// Where the players for exported games are.
std::filesystem::path TemplatesDirectory() {
  const StatusOr<std::filesystem::path> directory = ExecutableDirectory();
  return directory.ok() ? *directory / "templates" : std::filesystem::path();
}

Status Attach(const std::string& endpoint) {
  MO_ASSIGN_OR_RETURN(const std::unique_ptr<ProtocolOutput> output,
                      ProtocolOutput::TakeStandardOutput());
  return BridgeMcp(endpoint, *std::cin.rdbuf(),
                   [&](std::string_view text) { return output->Write(text); });
}

Status Run(const Arguments& arguments) {
  if (arguments.attach) return Attach(arguments.endpoint);
  constexpr size_t kLogEntries = 10'000;
  const auto log = std::make_shared<LogHistory>(kLogEntries);
  Logger logger;
  logger.AddSink(log);
  logger.AddSink(std::make_shared<ConsoleLogSink>());
  // Reports are about a project, so there is no place for them without one.
  const StatusOr<std::shared_ptr<CrashReporter>> crashes =
      CrashReporter::Create({}, "moengine-editor " MOENGINE_VERSION);
  if (crashes.ok()) logger.AddSink(*crashes);
  JobSystem jobs(JobSystem::DefaultWorkerCount());
  const bool has_window = arguments.command.empty() && !arguments.mcp;
  Editor editor(
      {.logger = &logger,
       .log = log.get(),
       .jobs = &jobs,
       .create_renderer =
           [](Renderer::Options options) {
             options.vulkan_library = VulkanLibrary();
             return Renderer::Create(std::move(options));
           },
       .interactive = has_window,
       .open_audio_device = has_window,
       .allow_outside_files = !arguments.no_outside_files,
       .download = arguments.no_network ? HttpGet() : HttpGet(HttpsGet),
       .templates = TemplatesDirectory(),
       .on_open =
           [&](const Project& project) {
             if (!crashes.ok()) return;
             (*crashes)->SetDirectory(project.files().root() / ".moengine" /
                                      "logs");
           }});
  // Without a project, one can be created or opened with a command.
  const auto open_project = [&]() -> Status {
    std::error_code error;
    if (!arguments.project.empty()) {
      return editor.OpenProject(arguments.project);
    }
    return std::filesystem::exists("project.json", error)
               ? editor.OpenProject(".")
               : OkStatus();
  };
  if (has_window) {
    return RunEditorWindow({.editor = &editor,
                            .log = log.get(),
                            .logger = &logger,
                            .jobs = &jobs,
                            .open_project = [&]() -> Status {
                              MO_RETURN_IF_ERROR(open_project());
                              return OpenFirstScene(editor, logger);
                            },
                            .vulkan_library = VulkanLibrary(),
                            .mcp_endpoint = arguments.endpoint,
                            .frame_limit = arguments.frames});
  }
  MO_RETURN_IF_ERROR(open_project());
  if (!arguments.mcp) return RunCommand(editor, arguments);
  // As project.open does.
  MO_RETURN_IF_ERROR(OpenFirstScene(editor, logger));

  MO_ASSIGN_OR_RETURN(const std::unique_ptr<ProtocolOutput> output,
                      ProtocolOutput::TakeStandardOutput());
  McpServer server(editor.commands(),
                   [&](std::string_view command, const Json& parameters,
                       std::string_view author) {
                     return editor.Run(command, parameters, author);
                   });
  const Status served =
      ServeMcp([&](std::string_view text) { return server.Handle(text); },
               *std::cin.rdbuf(),
               [&](std::string_view text) { return output->Write(text); });
  // An agent that is gone has not said that its changes may be lost.
  if (EditorSession* const session = editor.session()) {
    const Status saved = session->SaveRecoveryCopy();
    if (!saved.ok()) logger.Error("editor", saved.ToString());
  }
  return served;
}

int Main(const std::vector<std::string>& texts) {
  if (texts == std::vector<std::string>{"--help"}) {
    std::cout << kUsage;
    return 0;
  }
  const StatusOr<Arguments> arguments = ParseArguments(texts);
  if (!arguments.ok()) {
    std::cerr << arguments.status().message() << "\n" << kUsage;
    return 2;
  }
  const Status status = Run(*arguments);
  if (!status.ok()) {
    std::cerr << status << "\n";
    return 1;
  }
  return 0;
}

}  // namespace
}  // namespace moengine

int main(int argc, char** argv) {
  try {
    return moengine::Main(std::vector<std::string>(argv + 1, argv + argc));
  } catch (const std::exception& error) {
    // Only for lack of memory and the like.
    std::fputs(error.what(), stderr);
    return 1;
  }
}
