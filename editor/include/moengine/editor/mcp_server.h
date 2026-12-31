// The Model Context Protocol, with which AI agents use the editor.
//
// Speaks revision 2026-07-28, where each request stands for itself, and the
// older ones that begin with a handshake. See
// https://modelcontextprotocol.io/specification/2026-07-28

#ifndef MOENGINE_EDITOR_MCP_SERVER_H_
#define MOENGINE_EDITOR_MCP_SERVER_H_

#include <cstddef>
#include <functional>
#include <optional>
#include <streambuf>
#include <string>
#include <string_view>
#include <utility>

#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/editor/command_registry.h"

namespace moengine {

// Turns messages into commands, and results into messages. One for each client.
// Does not care how messages are transported.
class McpServer {
 public:
  // Runs a command, such as Editor::Run.
  using Run = std::function<StatusOr<Json>(std::string_view command,
                                           const Json& parameters,
                                           std::string_view author)>;

  // `commands` must outlive the server.
  McpServer(const CommandRegistry& commands, Run run)
      : commands_(commands), run_(std::move(run)) {}
  McpServer(const McpServer&) = delete;
  McpServer& operator=(const McpServer&) = delete;

  // Handles one message, and returns the answer, on one line without the end of
  // the line. Nothing if none is due.
  std::optional<std::string> Handle(std::string_view message);

 private:
  struct Request;

  Json Answer(const Json& message);
  // Sets the version that `request` uses. Returns an error object if there is
  // none in common, and null otherwise.
  Json ChooseVersion(Request& request) const;
  Json Initialize(const Request& request);
  Json Discover(const Request& request) const;
  Json ListTools(const Request& request) const;
  Json CallTool(const Request& request);

  const CommandRegistry& commands_;
  const Run run_;
  // From the handshake of older revisions. Empty without one.
  std::string session_version_;
  std::string session_client_;
};

// Longer messages are refused, so that a client cannot use up all memory.
inline constexpr size_t kMaxMcpMessageBytes = size_t{64} << 20;

// Gets whole lines.
using WriteLine = std::function<Status(std::string_view line)>;

// Gives the messages in `input`, one on each line, to `handle` until it ends,
// and writes the answers if there are any. Fails if one of both functions does.
// `handle` is McpServer::Handle, or passes them on to an editor elsewhere.
Status ServeMcp(const std::function<StatusOr<std::optional<std::string>>(
                    std::string_view message)>& handle,
                std::streambuf& input, const WriteLine& write);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_MCP_SERVER_H_
