#ifndef MOENGINE_APPS_EDITOR_PROTOCOL_OUTPUT_H_
#define MOENGINE_APPS_EDITOR_PROTOCOL_OUTPUT_H_

#include <cstdio>
#include <memory>
#include <string_view>

#include "moengine/core/status.h"

namespace moengine {

// Takes over the standard output for messages of a protocol. Whatever a library
// or driver prints there from now on goes to the standard error, where it
// cannot end up between the messages. Also makes sure that Windows changes no
// bytes of the standard input and of the messages.
class ProtocolOutput {
 public:
  static StatusOr<std::unique_ptr<ProtocolOutput>> TakeStandardOutput();
  ~ProtocolOutput();
  ProtocolOutput(const ProtocolOutput&) = delete;
  ProtocolOutput& operator=(const ProtocolOutput&) = delete;

  // Sends the text at once. Fails if nobody reads it any more.
  Status Write(std::string_view text);

 private:
  explicit ProtocolOutput(std::FILE* file) : file_(file) {}

  std::FILE* const file_;
};

}  // namespace moengine

#endif  // MOENGINE_APPS_EDITOR_PROTOCOL_OUTPUT_H_
