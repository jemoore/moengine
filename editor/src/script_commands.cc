#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/editor_session.h"
#include "moengine/editor/play_commands.h"
#include "moengine/reflect/references.h"
#include "moengine/script/function_registry.h"
#include "moengine/script/script_vm.h"

namespace moengine {
namespace {

constexpr std::string_view kAssets = "assets/";

struct ScriptPathRequest {
  std::string path;
};
struct ScriptText {
  std::string path;
  std::string text;
};
struct ScriptWritten {
  AssetRef script;
  bool is_new = false;
};
struct ScriptCheck {
  bool is_valid = false;
  std::string problem;
};

// The path as in references to assets: without the directory of all assets.
StatusOr<std::string> ScriptPath(std::string_view path) {
  if (path.starts_with(kAssets)) path.remove_prefix(kAssets.size());
  if (!path.ends_with(".lua")) {
    return Status(StatusCode::kInvalidArgument,
                  "the path of a script ends with .lua");
  }
  return std::string(path);
}

// Only whether it is valid Lua. Mistakes in names show when it runs.
Status Compile(const std::string& text, const std::string& path) {
  const FunctionRegistry functions;
  Logger nothing;
  ScriptVm vm(functions, {.logger = &nothing});
  return vm.Load(text, path).status();
}

StatusOr<ScriptText> ReadScript(const Project& project,
                                const ScriptPathRequest& request) {
  MO_ASSIGN_OR_RETURN(std::string path, ScriptPath(request.path));
  MO_ASSIGN_OR_RETURN(std::string text,
                      project.files().ReadFile(std::string(kAssets) + path));
  return ScriptText{.path = std::move(path), .text = std::move(text)};
}

StatusOr<ScriptWritten> WriteScript(const Project& project,
                                    EditorSession& session,
                                    const ScriptText& request) {
  MO_ASSIGN_OR_RETURN(const std::string path, ScriptPath(request.path));
  MO_RETURN_IF_ERROR(Compile(request.text, path));
  const std::string file = std::string(kAssets) + path;
  MO_ASSIGN_OR_RETURN(const bool exists, project.files().Exists(file));
  MO_RETURN_IF_ERROR(project.files().WriteFile(file, request.text));
  MO_RETURN_IF_ERROR(session.RefreshAssets());
  for (const AssetInfo* const asset : project.assets().List()) {
    if (asset->path == path) {
      return ScriptWritten{.script = {.id = asset->id, .path = asset->path},
                           .is_new = !exists};
    }
  }
  return Status(StatusCode::kInternal,
                "the script was written, but could not be imported; see "
                "log.read");
}

}  // namespace

void RegisterScriptCommands(CommandRegistry& registry,
                            const std::unique_ptr<Project>& project) {
  TypeRegistry& types = registry.types();
  types.Struct<ScriptPathRequest>("ScriptPathRequest")
      .Field("path", &ScriptPathRequest::path)
      .Doc("In the assets, such as \"scripts/player.lua\".")
      .Required();
  types.Struct<ScriptText>("ScriptText")
      .Field("path", &ScriptText::path)
      .Doc("In the assets, such as \"scripts/player.lua\".")
      .Required()
      .Field("text", &ScriptText::text)
      .Required();
  types.Struct<ScriptWritten>("ScriptWritten")
      .Field("script", &ScriptWritten::script)
      .Doc("For the component Script.")
      .Field("is_new", &ScriptWritten::is_new);
  types.Struct<ScriptCheck>("ScriptCheck")
      .Field("is_valid", &ScriptCheck::is_valid)
      .Field("problem", &ScriptCheck::problem)
      .Doc("The first mistake, with its line.");

  registry.Add<ScriptPathRequest, ScriptText>(
      "script.read", CommandKind::kRead, "Returns the text of a Lua script.",
      [&project](const EditorSession&, const ScriptPathRequest& request) {
        return ReadScript(*project, request);
      });
  registry.Add<ScriptText, ScriptWritten>(
      "script.write", CommandKind::kAction,
      "Creates or replaces a Lua script. Refuses text that is not valid Lua. A "
      "running game uses the new version at once.",
      [&project](EditorSession& session, const ScriptText& request) {
        return WriteScript(*project, session, request);
      });
  registry.Add<ScriptText, ScriptCheck>(
      "script.check", CommandKind::kRead,
      "Tells whether a text is valid Lua, without writing it. Finds no wrong "
      "names, which only show when the script runs.",
      [](const EditorSession&,
         const ScriptText& request) -> StatusOr<ScriptCheck> {
        const Status status = Compile(request.text, request.path);
        return ScriptCheck{.is_valid = status.ok(),
                           .problem = std::string(status.message())};
      });
}

}  // namespace moengine
