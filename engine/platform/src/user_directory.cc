#include "moengine/platform/user_directory.h"

#include <system_error>

#include "moengine/core/file_system.h"

#ifdef _WIN32
#include <shlobj.h>
#include <windows.h>
#else
#include <pwd.h>
#include <unistd.h>

#include <cstdlib>
#include <vector>
#endif

namespace moengine {
namespace {

// Empty if it is unknown.
#ifdef _WIN32
std::filesystem::path BaseDirectory() {
  PWSTR roaming = nullptr;
  std::filesystem::path directory;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr,
                                     &roaming))) {
    directory = roaming;
  }
  CoTaskMemFree(roaming);
  return directory;
}
#else
// A relative path would depend on where the program was started.
std::filesystem::path DirectoryFrom(const char* variable) {
  const char* const value = std::getenv(variable);  // NOLINT(concurrency-*)
  const std::filesystem::path path = value ? value : "";
  return path.is_absolute() ? path : std::filesystem::path();
}

std::filesystem::path HomeDirectory() {
  std::filesystem::path home = DirectoryFrom("HOME");
  if (!home.empty()) return home;
  passwd entry = {};
  passwd* found = nullptr;
  std::vector<char> buffer(size_t{16} << 10);
  if (getpwuid_r(getuid(), &entry, buffer.data(), buffer.size(), &found) == 0 &&
      found && found->pw_dir) {
    home = found->pw_dir;
  }
  return home;
}

std::filesystem::path BaseDirectory() {
#ifndef __APPLE__
  std::filesystem::path data = DirectoryFrom("XDG_DATA_HOME");
  if (!data.empty()) return data;
#endif
  std::filesystem::path home = HomeDirectory();
  if (home.empty()) return home;
#ifdef __APPLE__
  return home / "Library" / "Application Support";
#else
  return home / ".local" / "share";
#endif
}
#endif

}  // namespace

StatusOr<std::filesystem::path> UserDirectory(std::string_view name) {
  std::filesystem::path directory = BaseDirectory();
  if (directory.empty()) {
    return Status(StatusCode::kUnavailable, "the user has no directory");
  }
  directory /= PathFromUtf8(name);
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  if (error) {
    return Status(
        StatusCode::kUnavailable,
        "cannot create the directory of the user: " + error.message());
  }
  return directory;
}

}  // namespace moengine
