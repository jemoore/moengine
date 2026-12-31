// Lets programs of the same user on this computer ask each other something.

#ifndef MOENGINE_PLATFORM_LOCAL_SOCKET_H_
#define MOENGINE_PLATFORM_LOCAL_SOCKET_H_

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "moengine/core/status.h"

namespace moengine {

// Answers messages of clients. Uses Unix domain sockets, also on Windows, in a
// directory that only the current user can open. No network port is opened.
//
// A message is a line. Each gets one line as the answer, so clients need not
// guess whether to wait. Not thread-safe.
class LocalServer {
 public:
  // Neither the message nor the answer has the end of the line.
  using Answer = std::function<std::string(std::string_view message)>;

  struct Options {
    // What clients connect to: 1 to 32 of a-z, 0-9, "-" and "_".
    std::string name;
    // Called for each client that connects. Required.
    std::function<Answer()> new_client;
    // Clients that send longer ones are disconnected.
    size_t max_message_bytes = size_t{64} << 20;
  };

  // kAlreadyExists if another program has the name.
  static StatusOr<std::unique_ptr<LocalServer>> Listen(Options options);
  ~LocalServer();
  LocalServer(const LocalServer&) = delete;
  LocalServer& operator=(const LocalServer&) = delete;

  // Answers what has arrived. Call this often. Waits for nothing but the rest
  // of long messages, and for that only shortly.
  void Poll();

  int client_count() const;
  // Whether new clients can still find this. Systems may clean up directories
  // for temporary files. Then only a new server helps.
  bool IsReachable() const;

 private:
  class Impl;
  explicit LocalServer(std::unique_ptr<Impl> impl);

  std::unique_ptr<Impl> impl_;
};

// Not thread-safe.
class LocalClient {
 public:
  // kUnavailable if no server has this name.
  static StatusOr<std::unique_ptr<LocalClient>> Connect(
      const std::string& name);
  ~LocalClient();
  LocalClient(const LocalClient&) = delete;
  LocalClient& operator=(const LocalClient&) = delete;

  // Sends `message`, which must be a single line, and waits for the answer.
  // After a failure, the connection is of no use any more.
  StatusOr<std::string> Ask(std::string_view message);

 private:
  class Impl;
  explicit LocalClient(std::unique_ptr<Impl> impl);

  std::unique_ptr<Impl> impl_;
};

}  // namespace moengine

#endif  // MOENGINE_PLATFORM_LOCAL_SOCKET_H_
