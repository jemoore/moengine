// Everything that the editor can do, by name, with JSON parameters.
//
// Buttons, agents and the command line all use these commands, so that they can
// do the same things, and each edit can be undone.

#ifndef MOENGINE_EDITOR_COMMAND_REGISTRY_H_
#define MOENGINE_EDITOR_COMMAND_REGISTRY_H_

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>

#include "moengine/core/check.h"
#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/reflect/fields.h"
#include "moengine/reflect/type_info.h"
#include "moengine/reflect/type_registry.h"

namespace moengine {

class EditorSession;

enum class CommandKind {
  kRead,  // Changes nothing.
  kEdit,  // Only makes changes that can be undone.
  // Also changes files, which undo leaves as they are. Not allowed in a batch.
  kEditWithFiles,
  kAction,  // Everything else, such as saving. Not allowed in a batch.
};

// For commands without parameters.
struct NoParameters {};

struct Command {
  std::string name;  // Such as "entity.create".
  std::string doc;   // For people and agents.
  CommandKind kind = CommandKind::kRead;
  const StructInfo* parameters = nullptr;
  // An agent gets a member "png" of the result, a picture in Base64, as an
  // image.
  const StructInfo* result = nullptr;
  // Does not care about the history; use CommandRegistry::Run.
  std::function<StatusOr<Json>(EditorSession& session, const Json& parameters)>
      run;
  // Instead of `run`, for commands that work without an open project.
  std::function<StatusOr<Json>(const Json& parameters)> run_global;
};

class CommandRegistry {
 public:
  CommandRegistry() { types_.Struct<NoParameters>("NoParameters"); }
  CommandRegistry(const CommandRegistry&) = delete;
  CommandRegistry& operator=(const CommandRegistry&) = delete;

  // For the structs of parameters and results.
  TypeRegistry& types() { return types_; }
  const TypeRegistry& types() const { return types_; }

  // `handler` gets the session and a `const Parameters&`, and returns
  // StatusOr<Result>. Both structs must be registered. If it fails, or as part
  // of a batch that fails later, its edits are taken back.
  template <typename Parameters, typename Result, typename Handler>
  void Add(std::string_view name, CommandKind kind, std::string_view doc,
           Handler handler);

  // The same for a command that works without an open project. `handler` only
  // gets the parameters.
  template <typename Parameters, typename Result, typename Handler>
  void AddGlobal(std::string_view name, CommandKind kind, std::string_view doc,
                 Handler handler);

  // Sorted by name.
  const std::map<std::string, Command, std::less<>>& commands() const {
    return commands_;
  }
  // kNotFound, with a suggestion, if there is no such command.
  StatusOr<const Command*> Find(std::string_view name) const;

  // Runs a command. Its edits become one step of the history, which says that
  // it was `author`. If it fails, nothing has changed.
  StatusOr<Json> Run(EditorSession& session, std::string_view name,
                     const Json& parameters, std::string_view author) const;

 private:
  // See EditorSession::CompleteAssets.
  static StatusOr<Json> WithAssetIds(const EditorSession& session,
                                     const StructInfo& type, Json parameters);

  template <typename Parameters, typename Result>
  Command Describe(std::string_view name, CommandKind kind,
                   std::string_view doc) const;
  void Add(Command command);

  TypeRegistry types_;
  std::map<std::string, Command, std::less<>> commands_;
};

template <typename Parameters, typename Result>
Command CommandRegistry::Describe(std::string_view name, CommandKind kind,
                                  std::string_view doc) const {
  const StructInfo* const parameters = types_.Find<Parameters>();
  const StructInfo* const result = types_.Find<Result>();
  MO_CHECK(parameters && result, "register the structs of a command first");
  return {.name = std::string(name),
          .doc = std::string(doc),
          .kind = kind,
          .parameters = parameters,
          .result = result,
          .run = {},
          .run_global = {}};
}

template <typename Parameters, typename Result, typename Handler>
void CommandRegistry::Add(std::string_view name, CommandKind kind,
                          std::string_view doc, Handler handler) {
  Command command = Describe<Parameters, Result>(name, kind, doc);
  command.run = [parameters = command.parameters, result = command.result,
                 handler = std::move(handler)](
                    EditorSession& session,
                    const Json& json) -> StatusOr<Json> {
    MO_ASSIGN_OR_RETURN(const Json complete,
                        WithAssetIds(session, *parameters, json));
    Parameters values;
    MO_RETURN_IF_ERROR(ReadStruct(*parameters, complete, &values));
    const StatusOr<Result> output = handler(session, std::as_const(values));
    if (!output.ok()) return output.status();
    return GetFields(*result, &*output, FieldSelection::kAll);
  };
  Add(std::move(command));
}

template <typename Parameters, typename Result, typename Handler>
void CommandRegistry::AddGlobal(std::string_view name, CommandKind kind,
                                std::string_view doc, Handler handler) {
  Command command = Describe<Parameters, Result>(name, kind, doc);
  command.run_global =
      [parameters = command.parameters, result = command.result,
       handler = std::move(handler)](const Json& json) -> StatusOr<Json> {
    Parameters values;
    MO_RETURN_IF_ERROR(ReadStruct(*parameters, json, &values));
    const StatusOr<Result> output = handler(std::as_const(values));
    if (!output.ok()) return output.status();
    return GetFields(*result, &*output, FieldSelection::kAll);
  };
  Add(std::move(command));
}

}  // namespace moengine

#endif  // MOENGINE_EDITOR_COMMAND_REGISTRY_H_
