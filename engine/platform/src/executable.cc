#include "moengine/platform/executable.h"

#include <string>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>

#include <cstdint>
#endif

namespace moengine {
namespace {

// Empty if it is unknown.
std::filesystem::path ExecutablePath() {
#ifdef _WIN32
  std::wstring path(MAX_PATH, L'\0');
  while (true) {
    const DWORD size = GetModuleFileNameW(nullptr, path.data(),
                                          static_cast<DWORD>(path.size()));
    if (size == 0) return {};
    if (size < path.size()) return path.substr(0, size);
    path.resize(path.size() * 2);  // It was cut off.
  }
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string path(size, '\0');
  if (_NSGetExecutablePath(path.data(), &size) != 0) return {};
  return path.c_str();  // Without the zeros at the end.
#else
  std::error_code error;
  return std::filesystem::read_symlink("/proc/self/exe", error);
#endif
}

}  // namespace

StatusOr<std::filesystem::path> ExecutableDirectory() {
  std::error_code error;
  // It may have been started through a link.
  const std::filesystem::path path =
      std::filesystem::canonical(ExecutablePath(), error);
  if (error) {
    return Status(StatusCode::kUnavailable,
                  "cannot find this program: " + error.message());
  }
  return path.parent_path();
}

}  // namespace moengine
