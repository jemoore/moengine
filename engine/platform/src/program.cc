#include "moengine/platform/program.h"

#include <cstddef>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include <windows.h>

#include "moengine/core/file_system.h"
#else
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <system_error>
#include <thread>
#ifdef __APPLE__
#include <crt_externs.h>
#endif
#endif

namespace moengine {
namespace {

Status StoppedStatus(const std::string& program) {
  return Status(StatusCode::kResourceExhausted, program + " took too long");
}

#ifdef _WIN32

struct HandleCloser {
  void operator()(HANDLE handle) const { CloseHandle(handle); }
};
using UniqueHandle = std::unique_ptr<void, HandleCloser>;

// Says which handles a new program inherits. Without it, that would be all that
// any part of this program has marked as such.
class AttributeList {
 public:
  AttributeList() = default;
  ~AttributeList() {
    if (is_initialized_) DeleteProcThreadAttributeList(get());
  }
  AttributeList(const AttributeList&) = delete;
  AttributeList& operator=(const AttributeList&) = delete;

  // `handles` must exist until the program was started.
  bool SetInheritedHandles(std::span<HANDLE> handles) {
    SIZE_T size = 0;
    // Only tells the size.
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    memory_.resize(size);
    is_initialized_ =
        size > 0 && InitializeProcThreadAttributeList(get(), 1, 0, &size) != 0;
    return is_initialized_ &&
           UpdateProcThreadAttribute(
               get(), 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles.data(),
               handles.size_bytes(), nullptr, nullptr) != 0;
  }
  LPPROC_THREAD_ATTRIBUTE_LIST get() {
    return reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory_.data());
  }

 private:
  std::vector<std::byte> memory_;
  bool is_initialized_ = false;
};

// So that the program gets the same text: a program receives all arguments as
// one string and separates them itself, by these rules.
std::wstring Quoted(const std::wstring& argument) {
  std::wstring result = L"\"";
  size_t backslashes = 0;
  for (const wchar_t c : argument) {
    if (c == L'\\') {
      ++backslashes;
      continue;
    }
    // They only mean something in front of a quote.
    result.append(c == L'"' ? 2 * backslashes + 1 : backslashes, L'\\');
    backslashes = 0;
    result += c;
  }
  result.append(2 * backslashes, L'\\');
  return result + L"\"";
}

StatusOr<std::filesystem::path> FindSystemProgram(const std::string& name) {
  std::filesystem::path path = PathFromUtf8(name);
  if (!path.is_absolute()) {
    std::wstring directory(MAX_PATH, L'\0');
    const UINT size = GetSystemDirectoryW(directory.data(),
                                          static_cast<UINT>(directory.size()));
    if (size == 0 || size >= directory.size()) {
      return Status(StatusCode::kUnavailable,
                    "cannot find the directory of Windows");
    }
    directory.resize(size);
    path = std::filesystem::path(directory) / path;
    if (!path.has_extension()) path += L".exe";
  }
  return path;
}

#endif

}  // namespace

#ifdef _WIN32

StatusOr<int> RunProgram(const std::string& program,
                         std::span<const std::string> arguments,
                         std::chrono::milliseconds time_limit,
                         const std::filesystem::path& output) {
  MO_ASSIGN_OR_RETURN(const std::filesystem::path path,
                      FindSystemProgram(program));
  std::wstring command = Quoted(path.wstring());
  for (const std::string& argument : arguments) {
    command += L' ';
    command += Quoted(PathFromUtf8(argument).wstring());
  }
  // It inherits nothing but the file, so it cannot disturb the messages for
  // agents.
  STARTUPINFOEXW startup = {};
  startup.StartupInfo.cb = sizeof(startup);
  UniqueHandle file;
  AttributeList attributes;
  HANDLE inherited[1] = {};
  if (!output.empty()) {
    SECURITY_ATTRIBUTES inheritable = {.nLength = sizeof(inheritable),
                                       .lpSecurityDescriptor = nullptr,
                                       .bInheritHandle = TRUE};
    const HANDLE handle = CreateFileW(
        output.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inheritable,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
      return Status(StatusCode::kUnavailable, "cannot write what it prints");
    }
    file.reset(handle);
    inherited[0] = handle;
    if (!attributes.SetInheritedHandles(inherited)) {
      return Status(StatusCode::kUnavailable, "cannot start " + program);
    }
    startup.lpAttributeList = attributes.get();
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdOutput = handle;
    startup.StartupInfo.hStdError = handle;
  }
  PROCESS_INFORMATION process = {};
  if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr,
                      /*bInheritHandles=*/file != nullptr,
                      CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                      nullptr, &startup.StartupInfo, &process)) {
    const DWORD error = GetLastError();
    const bool is_missing =
        error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
    return Status(is_missing ? StatusCode::kNotFound : StatusCode::kUnavailable,
                  "cannot start " + program + ": error " +
                      std::to_string(error) + " of Windows");
  }
  const UniqueHandle handle(process.hProcess);
  const UniqueHandle thread(process.hThread);
  if (WaitForSingleObject(handle.get(),
                          static_cast<DWORD>(time_limit.count())) !=
      WAIT_OBJECT_0) {
    TerminateProcess(handle.get(), 1);
    WaitForSingleObject(handle.get(), INFINITE);
    return StoppedStatus(program);
  }
  DWORD code = 0;
  if (!GetExitCodeProcess(handle.get(), &code)) {
    return Status(StatusCode::kUnavailable,
                  "cannot tell how " + program + " ended");
  }
  return static_cast<int>(code);
}

#else

StatusOr<int> RunProgram(const std::string& program,
                         std::span<const std::string> arguments,
                         std::chrono::milliseconds time_limit,
                         const std::filesystem::path& output) {
  using Clock = std::chrono::steady_clock;
  // The function wants text that it could change, but does not.
  std::vector<std::string> texts = {program};
  texts.insert(texts.end(), arguments.begin(), arguments.end());
  std::vector<char*> pointers;
  pointers.reserve(texts.size() + 1);
  for (std::string& text : texts) pointers.push_back(text.data());
  pointers.push_back(nullptr);

  posix_spawn_file_actions_t actions{};
  int error = posix_spawn_file_actions_init(&actions);
  if (error == 0) {
    const std::unique_ptr<posix_spawn_file_actions_t,
                          int (*)(posix_spawn_file_actions_t*)>
        destroyer(&actions, &posix_spawn_file_actions_destroy);
    // It must not read or write the messages for agents.
    for (const int file : {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO}) {
      if (error != 0) break;
      error = posix_spawn_file_actions_addopen(&actions, file, "/dev/null",
                                               O_RDWR, 0);
    }
    if (error == 0 && !output.empty()) {
      error = posix_spawn_file_actions_addopen(
          &actions, STDOUT_FILENO, output.c_str(), O_WRONLY | O_CREAT | O_TRUNC,
          0600);
    }
    if (error == 0 && !output.empty()) {
      error = posix_spawn_file_actions_adddup2(&actions, STDOUT_FILENO,
                                               STDERR_FILENO);
    }
#ifdef __APPLE__
    char* const* const variables = *_NSGetEnviron();
#else
    char* const* const variables = environ;
#endif
    pid_t process = 0;
    if (error == 0) {
      error = posix_spawnp(&process, program.c_str(), &actions, nullptr,
                           pointers.data(), variables);
    }
    if (error == 0) {
      const Clock::time_point deadline = Clock::now() + time_limit;
      bool is_stopped = false;
      int state = 0;
      while (true) {
        const pid_t result = waitpid(process, &state, is_stopped ? 0 : WNOHANG);
        if (result == process) break;
        if (result < 0 && errno != EINTR) {
          return Status(StatusCode::kUnavailable,
                        "cannot tell how " + program + " ended");
        }
        if (is_stopped || result < 0) continue;
        if (Clock::now() >= deadline) {
          kill(process, SIGKILL);
          is_stopped = true;
          continue;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
      if (is_stopped) return StoppedStatus(program);
      if (WIFEXITED(state)) return WEXITSTATUS(state);
      return Status(StatusCode::kUnavailable, program + " crashed");
    }
  }
  return Status(
      error == ENOENT ? StatusCode::kNotFound : StatusCode::kUnavailable,
      "cannot start " + program + ": " +
          std::generic_category().message(error));
}

#endif

}  // namespace moengine
