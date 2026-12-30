#include "moengine/editor/http.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string_view>
#include <system_error>
#include <vector>

#include "http_status.h"
#include "moengine/core/file_system.h"
#include "moengine/core/uuid.h"
#include "moengine/platform/program.h"

namespace moengine {
namespace {

// Agents often give up on a command after a minute.
constexpr std::chrono::seconds kTimeLimit(40);
// Servers want to know which program it is.
constexpr const char* kUserAgent = "moengine/" MOENGINE_VERSION;

// Deletes the directory in the end.
class TemporaryDirectory {
 public:
  TemporaryDirectory() {
    std::error_code error;
    path_ = std::filesystem::temp_directory_path(error) /
            ("moengine-" + Uuid::Random().ToString());
    std::filesystem::create_directory(path_, error);
  }
  ~TemporaryDirectory() {
    std::error_code error;
    std::filesystem::remove_all(path_, error);
  }
  TemporaryDirectory(const TemporaryDirectory&) = delete;
  TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

  const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

// Exit codes are in the manual of curl.
Status CurlStatus(int code) {
  switch (code) {
    case 0:
      return OkStatus();
    case 5:
    case 6:
    case 7:
      return Status(StatusCode::kUnavailable,
                    "cannot reach the server; is there a connection to the "
                    "internet?");
    case 28:
      return Status(StatusCode::kUnavailable, "the download took too long");
    case 63:
      return Status(StatusCode::kResourceExhausted, "the file is too large");
    default:
      return Status(
          StatusCode::kUnavailable,
          "the download failed: error " + std::to_string(code) + " of curl");
  }
}

// The path of a file in `files`, for a program.
std::string PathText(const FileSystem& files, std::string_view name) {
  const std::u8string path = (files.root() / name).generic_u8string();
  return {path.begin(), path.end()};
}

}  // namespace

Status StatusFromHttpHeaders(std::string_view headers) {
  // A line such as "HTTP/2 404" begins the headers of each answer.
  std::string code = "nothing";
  while (!headers.empty()) {
    const std::string_view line = headers.substr(0, headers.find('\n'));
    headers.remove_prefix(std::min(line.size() + 1, headers.size()));
    const size_t space = line.find(' ');
    if (line.starts_with("HTTP/") && space != std::string_view::npos) {
      code = line.substr(space + 1, 3);
    }
  }
  if (code == "200") return OkStatus();
  return Status(
      code == "404" ? StatusCode::kNotFound : StatusCode::kUnavailable,
      "the server answered " + code);
}

StatusOr<std::string> HttpsGet(const std::string& url, size_t max_bytes) {
  if (!url.starts_with("https://") ||
      !std::ranges::all_of(url, [](char c) { return c > ' ' && c < 0x7f; })) {
    return Status(StatusCode::kInvalidArgument, "not an address for https");
  }
  const TemporaryDirectory directory;
  MO_ASSIGN_OR_RETURN(const FileSystem files,
                      FileSystem::Open(directory.path()));
  constexpr std::string_view kFile = "download";
  constexpr std::string_view kHeaders = "headers";
  // --disable must be the first. It ignores the configuration file of the user.
  const std::vector<std::string> arguments = {
      "--disable",
      "--silent",
      "--globoff",
      "--proto",
      "=https",
      "--max-filesize",
      std::to_string(max_bytes),
      "--connect-timeout",
      "10",
      "--max-time",
      std::to_string(kTimeLimit.count()),
      "--user-agent",
      kUserAgent,
      "--output",
      PathText(files, kFile),
      "--dump-header",
      PathText(files, kHeaders),
      "--url",
      url,
  };
  const StatusOr<int> code =
      RunProgram("curl", arguments, kTimeLimit + std::chrono::seconds(5));
  if (!code.ok()) {
    if (code.status().code() != StatusCode::kNotFound) return code.status();
    return Status(StatusCode::kUnavailable,
                  "downloads need the program curl, which is not installed");
  }
  MO_RETURN_IF_ERROR(CurlStatus(*code));
  // Not with --fail, whose exit code depends on the version of HTTP.
  MO_ASSIGN_OR_RETURN(const std::string headers, files.ReadFile(kHeaders));
  MO_RETURN_IF_ERROR(StatusFromHttpHeaders(headers));
  // Also here, because curl does not always know the size before.
  return files.ReadFile(kFile, max_bytes);
}

}  // namespace moengine
