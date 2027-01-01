#include "moengine/editor/command_registry.h"

#include <utility>
#include <vector>

#include "moengine/core/suggest.h"
#include "moengine/editor/editor_session.h"

namespace moengine {

void CommandRegistry::Add(Command command) {
  MO_CHECK(!command.doc.empty(), "commands need a description");
  const std::string name = command.name;
  MO_CHECK(commands_.emplace(name, std::move(command)).second,
           "command registered twice");
}

StatusOr<const Command*> CommandRegistry::Find(std::string_view name) const {
  if (const auto it = commands_.find(name); it != commands_.end()) {
    return &it->second;
  }
  std::vector<std::string_view> names;
  names.reserve(commands_.size());
  for (const auto& [other, command] : commands_) names.push_back(other);
  return Status(StatusCode::kNotFound, "unknown command \"" +
                                           std::string(name) + "\"" +
                                           DidYouMean(name, names));
}

StatusOr<Json> CommandRegistry::WithAssetIds(const EditorSession& session,
                                             const StructInfo& type,
                                             Json parameters) {
  MO_RETURN_IF_ERROR(session.CompleteAssets(type, parameters));
  return parameters;
}

StatusOr<Json> CommandRegistry::Run(EditorSession& session,
                                    std::string_view name,
                                    const Json& parameters,
                                    std::string_view author) const {
  MO_ASSIGN_OR_RETURN(const Command* const command, Find(name));
  // It may even replace the session.
  if (command->run_global) return command->run_global(parameters);
  StatusOr<Json> result = command->run(session, parameters);
  if (!result.ok()) {
    session.Rollback();
    return result;
  }
  MO_CHECK(command->kind == CommandKind::kEdit ||
               command->kind == CommandKind::kEditWithFiles ||
               !session.editor().has_edits(),
           "only edits may change the scene");
  session.Commit(name, author);
  return result;
}

}  // namespace moengine
