#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/editor/command_registry.h"
#include "moengine/editor/editor_session.h"
#include "moengine/editor/scene_commands.h"

namespace moengine {
namespace {

struct HistoryRequest {
  int limit = 20;
};
struct HistoryStep {
  std::string command;
  std::string author;
};
struct History {
  std::vector<HistoryStep> undo;
  std::vector<HistoryStep> redo;
};
struct BatchCommand {
  std::string command;
  Json params = Json::object();
};
struct BatchRequest {
  std::vector<BatchCommand> commands;
};
struct BatchResult {
  std::vector<Json> results;
};

HistoryStep Describe(const EditorSession::HistoryEntry& entry) {
  return {.command = entry.command, .author = entry.author};
}

StatusOr<History> GetHistory(const EditorSession& session,
                             const HistoryRequest& request) {
  const auto describe = [&](const auto& steps) {
    std::vector<HistoryStep> result;
    const auto count =
        std::min(steps.size(), static_cast<size_t>(request.limit));
    result.reserve(count);
    for (size_t i = 0; i < count; ++i) {
      result.push_back(Describe(steps[steps.size() - 1 - i]));
    }
    return result;
  };
  return History{.undo = describe(session.undo_steps()),
                 .redo = describe(session.redo_steps())};
}

StatusOr<HistoryStep> Undo(EditorSession& session, const NoParameters&) {
  MO_ASSIGN_OR_RETURN(const auto* const entry, session.Undo());
  return Describe(*entry);
}

StatusOr<HistoryStep> Redo(EditorSession& session, const NoParameters&) {
  MO_ASSIGN_OR_RETURN(const auto* const entry, session.Redo());
  return Describe(*entry);
}

// Replaces each {"$result": 0, "field": "entity"} by that field of the result
// of command 0.
Status FillInResults(const std::vector<Json>& results, Json& json) {
  if (!json.is_structured()) return OkStatus();
  if (!json.is_object() || !json.contains("$result")) {
    for (Json& element : json) {
      MO_RETURN_IF_ERROR(FillInResults(results, element));
    }
    return OkStatus();
  }
  const Json& index = json["$result"];
  if (json.size() != 2 || !json.contains("field") ||
      !json["field"].is_string() || !index.is_number_integer() || index < 0) {
    return Status(
        StatusCode::kInvalidArgument,
        R"(expected {"$result": <number of a command>, "field": <name>})");
  }
  if (index.get<uint64_t>() >= results.size()) {
    return Status(StatusCode::kInvalidArgument,
                  "\"$result\" must be the number of an earlier command, "
                  "counting from 0");
  }
  const Json& result = results[index.get<size_t>()];
  const auto field = result.find(json["field"].get_ref<const std::string&>());
  if (field == result.end()) {
    return Status(StatusCode::kInvalidArgument,
                  "the result of command " + index.dump() + " has no field \"" +
                      json["field"].get<std::string>() + "\"");
  }
  json = Json(*field);
  return OkStatus();
}

StatusOr<Json> RunInBatch(const CommandRegistry& registry,
                          EditorSession& session, const BatchCommand& step,
                          const std::vector<Json>& results) {
  MO_ASSIGN_OR_RETURN(const Command* const command,
                      registry.Find(step.command));
  if (command->kind == CommandKind::kAction ||
      command->kind == CommandKind::kEditWithFiles ||
      command->name == "edit.batch") {
    return Status(StatusCode::kInvalidArgument,
                  "not allowed in a batch, because it does more than edit the "
                  "scene; call it by itself");
  }
  Json parameters = step.params;
  MO_RETURN_IF_ERROR(FillInResults(results, parameters));
  return command->run_global ? command->run_global(parameters)
                             : command->run(session, parameters);
}

StatusOr<BatchResult> RunBatch(const CommandRegistry& registry,
                               EditorSession& session,
                               const BatchRequest& request) {
  BatchResult batch;
  for (size_t i = 0; i < request.commands.size(); ++i) {
    const BatchCommand& step = request.commands[i];
    StatusOr<Json> result = RunInBatch(registry, session, step, batch.results);
    if (!result.ok()) {
      return result.status().WithContext("commands[" + std::to_string(i) +
                                         "] " + step.command);
    }
    batch.results.push_back(*std::move(result));
  }
  return batch;
}

}  // namespace

void RegisterEditCommands(CommandRegistry& registry) {
  TypeRegistry& types = registry.types();
  types.Struct<HistoryRequest>("HistoryRequest")
      .Field("limit", &HistoryRequest::limit)
      .Range(1, 1000);
  types.Struct<HistoryStep>("HistoryStep")
      .Field("command", &HistoryStep::command)
      .Field("author", &HistoryStep::author);
  types.Struct<History>("History")
      .Field("undo", &History::undo)
      .Doc("What edit.undo would take back, the next one first.")
      .Field("redo", &History::redo);
  types.Struct<BatchCommand>("BatchCommand")
      .Field("command", &BatchCommand::command)
      .Doc("Such as entity.create.")
      .Required()
      .Field("params", &BatchCommand::params)
      .Doc(
          "To use the result of an earlier command of the batch, write "
          "{\"$result\": 0, \"field\": \"entity\"} in place of a value, with "
          "the number of the command, counting from 0.");
  types.Struct<BatchRequest>("BatchRequest")
      .Field("commands", &BatchRequest::commands)
      .Required();
  types.Struct<BatchResult>("BatchResult")
      .Field("results", &BatchResult::results)
      .Doc("One for each command.");

  registry.Add<HistoryRequest, History>(
      "edit.history", CommandKind::kRead,
      "Lists the latest edits and who made them.", GetHistory);
  registry.Add<NoParameters, HistoryStep>(
      "edit.undo", CommandKind::kAction,
      "Takes back the last edit, whoever made it, and returns what it was.",
      Undo);
  registry.Add<NoParameters, HistoryStep>(
      "edit.redo", CommandKind::kAction,
      "Repeats the last edit that was undone.", Redo);
  registry.Add<BatchRequest, BatchResult>(
      "edit.batch", CommandKind::kEdit,
      "Runs several commands as one edit. If one fails, all are taken back.",
      [&registry](EditorSession& session, const BatchRequest& request) {
        return RunBatch(registry, session, request);
      });
}

}  // namespace moengine
