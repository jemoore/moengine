#include "protocol_output.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>

#include <csignal>
#endif

namespace moengine {
namespace {

#ifdef _WIN32
int Duplicate(int file) { return _dup(file); }
bool Replace(int by, int file) { return _dup2(by, file) == 0; }
int NumberOf(std::FILE* file) { return _fileno(file); }
std::FILE* OpenForWriting(int file) { return _fdopen(file, "wb"); }
void Close(int file) { _close(file); }

bool PrepareStreams(int output) {
  return _setmode(_fileno(stdin), _O_BINARY) != -1 &&
         _setmode(output, _O_BINARY) != -1;
}
#else
int Duplicate(int file) { return dup(file); }
bool Replace(int by, int file) { return dup2(by, file) != -1; }
int NumberOf(std::FILE* file) { return fileno(file); }
std::FILE* OpenForWriting(int file) { return fdopen(file, "wb"); }
void Close(int file) { close(file); }

bool PrepareStreams(int /*output*/) {
  // Writing then fails instead of ending the program if the client is gone.
  return std::signal(SIGPIPE, SIG_IGN) != SIG_ERR;
}
#endif

}  // namespace

StatusOr<std::unique_ptr<ProtocolOutput>> ProtocolOutput::TakeStandardOutput() {
  const auto fail = [] {
    return Status(StatusCode::kUnavailable,
                  "cannot use the standard output for messages");
  };
  if (std::fflush(stdout) != 0) return fail();
  const int output = Duplicate(NumberOf(stdout));
  if (output == -1) return fail();
  if (!PrepareStreams(output) || !Replace(NumberOf(stderr), NumberOf(stdout))) {
    Close(output);
    return fail();
  }
  std::FILE* const file = OpenForWriting(output);
  if (!file) {
    Close(output);
    return fail();
  }
  return std::unique_ptr<ProtocolOutput>(new ProtocolOutput(file));
}

// Every message was sent already, so nothing can be lost here.
ProtocolOutput::~ProtocolOutput() { static_cast<void>(std::fclose(file_)); }

Status ProtocolOutput::Write(std::string_view text) {
  if (std::fwrite(text.data(), 1, text.size(), file_) != text.size() ||
      std::fflush(file_) != 0) {
    return Status(StatusCode::kUnavailable, "the client is gone");
  }
  return OkStatus();
}

}  // namespace moengine
