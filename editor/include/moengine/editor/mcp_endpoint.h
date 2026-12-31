// Lets AI agents join an editor that is already open.

#ifndef MOENGINE_EDITOR_MCP_ENDPOINT_H_
#define MOENGINE_EDITOR_MCP_ENDPOINT_H_

#include <chrono>
#include <memory>
#include <streambuf>
#include <string>

#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/command_registry.h"
#include "moengine/editor/mcp_server.h"
#include "moengine/platform/local_socket.h"

namespace moengine {

// The name that windows and agents use unless they are told another one.
inline constexpr const char* kDefaultMcpEndpoint = "editor";

// In the editor with the window. Only programs of the same user can connect.
// If another window has the name, waits until that is closed.
class McpEndpoint {
 public:
  // `commands` and `logger` must outlive this.
  McpEndpoint(std::string name, const CommandRegistry& commands,
              McpServer::Run run, Logger& logger);

  // Runs what agents have sent. Call once per frame, when nothing else uses the
  // editor, with the time since the last one.
  void Update(std::chrono::nanoseconds real_delta);

  bool is_listening() const { return server_ != nullptr; }

 private:
  void Listen();

  const std::string name_;
  const CommandRegistry& commands_;
  const McpServer::Run run_;
  Logger& logger_;
  std::unique_ptr<LocalServer> server_;
  std::chrono::nanoseconds until_check_{};
  std::string problem_;  // The last one that was reported.
  int client_count_ = 0;
};

// In the program that an agent starts: passes messages between the agent and
// the editor with the endpoint `name`, until `input` ends. Fails if there is no
// such editor, or when it is closed.
Status BridgeMcp(const std::string& name, std::streambuf& input,
                 const WriteLine& write);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_MCP_ENDPOINT_H_
