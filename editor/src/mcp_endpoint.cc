#include "moengine/editor/mcp_endpoint.h"

#include <optional>
#include <string_view>
#include <utility>

namespace moengine {

McpEndpoint::McpEndpoint(std::string name, const CommandRegistry& commands,
                         McpServer::Run run, Logger& logger)
    : name_(std::move(name)),
      commands_(commands),
      run_(std::move(run)),
      logger_(logger) {}

void McpEndpoint::Listen() {
  StatusOr<std::unique_ptr<LocalServer>> server = LocalServer::Listen(
      {.name = name_, .new_client = [this]() -> LocalServer::Answer {
         // Counted here, because an agent can be gone again after one Poll.
         ++client_count_;
         logger_.Info("mcp", "an agent has joined");
         const auto agent = std::make_shared<McpServer>(commands_, run_);
         return [agent](std::string_view message) {
           return agent->Handle(message).value_or("");
         };
       }});
  if (server.ok()) {
    server_ = *std::move(server);
    problem_.clear();
    return;
  }
  // This is tried again and again, but once is enough to say so.
  const std::string problem = server.status().ToString();
  if (problem == problem_) return;
  problem_ = problem;
  if (server.status().code() == StatusCode::kAlreadyExists) {
    logger_.Info("mcp", "agents join another window, which was opened first");
  } else {
    logger_.Warning("mcp", "agents cannot join: " + problem);
  }
}

void McpEndpoint::Update(std::chrono::nanoseconds real_delta) {
  constexpr std::chrono::seconds kCheckInterval{2};
  until_check_ -= real_delta;
  if (until_check_ <= std::chrono::nanoseconds(0)) {
    until_check_ = kCheckInterval;
    // Agents that have joined need no file, so they are not disturbed.
    if (server_ && client_count_ == 0 && !server_->IsReachable()) {
      server_.reset();
    }
    if (!server_) Listen();
  }
  if (!server_) return;
  server_->Poll();
  for (; client_count_ > server_->client_count(); --client_count_) {
    logger_.Info("mcp", "an agent has left");
  }
}

Status BridgeMcp(const std::string& name, std::streambuf& input,
                 const WriteLine& write) {
  StatusOr<std::unique_ptr<LocalClient>> client = LocalClient::Connect(name);
  if (!client.ok()) {
    return client.status().WithContext("no open editor was found");
  }
  return ServeMcp(
      [&](std::string_view message) -> StatusOr<std::optional<std::string>> {
        StatusOr<std::string> answer = (*client)->Ask(message);
        if (!answer.ok()) {
          return answer.status().WithContext("the editor is gone");
        }
        // Not every message is answered.
        if (answer->empty()) return std::optional<std::string>();
        return std::optional<std::string>(*std::move(answer));
      },
      input, write);
}

}  // namespace moengine
