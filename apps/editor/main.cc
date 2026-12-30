// The editor. There is no window yet: agents use it through MCP, and scripts
// run single commands.

#include <cstddef>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "moengine/core/job_system.h"
#include "moengine/core/json.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/asset_commands.h"
#include "moengine/editor/command_registry.h"
#include "moengine/editor/editor_session.h"
#include "moengine/editor/engine_commands.h"
#include "moengine/editor/log_history.h"
#include "moengine/editor/mcp_server.h"
#include "moengine/editor/play_commands.h"
#include "moengine/editor/play_mode.h"
#include "moengine/editor/project.h"
#include "moengine/editor/scene_commands.h"
#include "moengine/platform/executable.h"
#include "moengine/renderer/renderer.h"
#include "moengine/runtime/game.h"
#include "protocol_output.h"

namespace moengine {
namespace {

constexpr std::string_view kUsage = R"(Usage:
  moengine-editor --headless --mcp [--project DIRECTORY]
      Lets an AI agent control the editor. Speaks the Model Context Protocol on
      the standard input and output.
  moengine-editor run COMMAND [--project DIRECTORY] [--scene PATH] [--json PARAMETERS]
      Runs one command and prints its result. With --scene, opens that scene
      first, and saves it if the command changes it.
The project is the current directory by default. With --no-outside-files,
asset.import cannot read files from elsewhere.
)";

struct Arguments {
  std::string project = ".";
  std::string command;  // For "run".
  std::string scene;
  std::string json = "{}";
  bool headless = false;
  bool mcp = false;
  bool no_outside_files = false;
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
    if (text == "--mcp") {
      arguments.mcp = true;
      continue;
    }
    std::string* const value = text == "--project"       ? &arguments.project
                               : text == "--scene"       ? &arguments.scene
                               : text == "--json"        ? &arguments.json
                               : text == "run" && i == 0 ? &arguments.command
                                                         : nullptr;
    if (!value) return invalid("unknown argument \"" + text + "\"");
    if (++i == texts.size()) return invalid(text + " needs a value");
    *value = texts[i];
  }
  const bool is_run = !arguments.command.empty();
  if (is_run == arguments.mcp || arguments.mcp != arguments.headless) {
    return invalid("use either \"run\" or \"--headless --mcp\"");
  }
  if (!is_run && (!arguments.scene.empty() || arguments.json != "{}")) {
    return invalid("--scene and --json are for \"run\"");
  }
  return arguments;
}

Status RunCommand(const CommandRegistry& commands, EditorSession& session,
                  const Arguments& arguments) {
  constexpr std::string_view kAuthor = "command line";
  StatusOr<Json> parameters = ParseJson(arguments.json);
  if (!parameters.ok()) return parameters.status().WithContext("--json");
  if (!arguments.scene.empty()) {
    MO_RETURN_IF_ERROR(
        commands
            .Run(session, "scene.open", {{"path", arguments.scene}}, kAuthor)
            .status());
  }
  MO_ASSIGN_OR_RETURN(
      const Json result,
      commands.Run(session, arguments.command, *parameters, kAuthor));
  if (!arguments.scene.empty() && session.is_modified()) {
    MO_RETURN_IF_ERROR(session.SaveScene("", /*overwrite=*/false));
  }
  MO_ASSIGN_OR_RETURN(const std::string text,
                      WriteJson(result, JsonStyle::kPretty));
  std::cout << text;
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

Status Run(const Arguments& arguments) {
  constexpr size_t kLogEntries = 10'000;
  const auto log = std::make_shared<LogHistory>(kLogEntries);
  Logger logger;
  logger.AddSink(log);
  logger.AddSink(std::make_shared<ConsoleLogSink>());
  ComponentRegistry components;
  RegisterEngineComponents(components);
  CommandRegistry commands;
  RegisterEngineCommands(commands);
  RegisterSceneCommands(commands);
  RegisterEditCommands(commands);

  JobSystem jobs(JobSystem::DefaultWorkerCount());
  MO_ASSIGN_OR_RETURN(const std::unique_ptr<Project> project,
                      Project::Open(arguments.project, components, logger));
  PlayMode play({.project = project.get(),
                 .components = &components,
                 .logger = &logger,
                 .jobs = &jobs,
                 .create_renderer = [](Renderer::Options options) {
                   options.vulkan_library = VulkanLibrary();
                   return Renderer::Create(std::move(options));
                 }});
  RegisterPlayCommands(commands, play, *log);
  RegisterViewCommands(commands, play);
  RegisterScriptCommands(commands, *project);
  RegisterAssetCommands(commands, *project,
                        {.allow_outside_files = !arguments.no_outside_files});
  RegisterPrefabCommands(commands, *project);
  EditorSession session(
      {.files = project->files(),
       .components = &components,
       .read_prefab =
           [&](const AssetRef& asset) { return project->ReadPrefab(asset); },
       .refresh_assets = [&] { return play.RefreshAssets(); }});
  if (!arguments.mcp) return RunCommand(commands, session, arguments);

  MO_ASSIGN_OR_RETURN(const std::unique_ptr<ProtocolOutput> output,
                      ProtocolOutput::TakeStandardOutput());
  McpServer server(commands, session);
  return ServeMcp(server, *std::cin.rdbuf(),
                  [&](std::string_view text) { return output->Write(text); });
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
