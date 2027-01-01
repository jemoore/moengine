#include "moengine/platform/crash_reporter.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <format>
#include <iterator>
#include <mutex>
#include <string>
#include <utility>

#include "moengine/core/check.h"

#ifdef _WIN32
#include <windows.h>

#include <csignal>
#else
#include <execinfo.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <csignal>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <pthread.h>
#include <sys/ucontext.h>
#endif
#endif

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define MOENGINE_HAS_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define MOENGINE_HAS_SANITIZER 1
#endif
#endif

namespace moengine {
namespace {

using PathChar = std::filesystem::path::value_type;

constexpr size_t kMaxPath = 4096;
constexpr size_t kMaxReason = 1024;
constexpr size_t kLogBytes = size_t{32} * 1024;
constexpr int kMaxFrames = 64;

// After a crash, hardly anything still works: no memory can be allocated, and
// no lock can be taken. So everything is prepared, and only the simplest
// functions of the system are used.
struct Paths {
  std::array<PathChar, kMaxPath> parent = {};
  std::array<PathChar, kMaxPath> directory = {};
  std::array<PathChar, kMaxPath> file = {};
};

// Keeps the end of a text that grows. A crash while another thread writes can
// only garble the text.
class TextRing {
 public:
  void Add(std::string_view text) {
    size_t end = end_.load(std::memory_order_relaxed);
    for (const char c : text) bytes_[end++ % kLogBytes] = c;
    end_.store(end, std::memory_order_release);
  }

  // Calls `write` with the parts in order. Begins with a whole line.
  template <typename Function>
  void Visit(const Function& write) const {
    const size_t end = end_.load(std::memory_order_acquire);
    size_t begin = 0;
    if (end > kLogBytes) {
      begin = end - kLogBytes;
      while (begin < end && bytes_[begin % kLogBytes] != '\n') ++begin;
      if (begin < end) ++begin;
    }
    while (begin < end) {
      const size_t offset = begin % kLogBytes;
      const size_t count = std::min(end - begin, kLogBytes - offset);
      write(std::string_view(bytes_.data() + offset, count));
      begin += count;
    }
  }

 private:
  std::array<char, kLogBytes> bytes_ = {};
  std::atomic<size_t> end_ = 0;
};

void Copy(const std::filesystem::path& path,
          std::array<PathChar, kMaxPath>& to) {
  const auto& text = path.native();
  MO_CHECK(text.size() < to.size(), "the path was not checked");
  std::ranges::copy(text, to.begin());
  to[text.size()] = 0;
}

}  // namespace

struct CrashReporter::Impl {
  std::string header;
  std::string file_name;

  // The one that `current` names is in use, and the other one can be changed.
  std::mutex mutex;  // For those who change it.
  std::array<Paths, 2> paths;
  std::atomic<size_t> current = 0;

  TextRing log;
  // What an exception or a failed check says.
  std::array<char, kMaxReason> reason = {};
  std::atomic<size_t> reason_size = 0;
  std::atomic<bool> has_crashed = false;
  std::atomic<bool> is_done = false;

  std::terminate_handler old_terminate = nullptr;
#ifdef _WIN32
  LPTOP_LEVEL_EXCEPTION_FILTER old_filter = nullptr;
  void (*old_abort)(int) = nullptr;
#else
  static constexpr std::array<int, 5> kSignals = {SIGSEGV, SIGBUS, SIGILL,
                                                  SIGFPE, SIGABRT};
  std::array<struct sigaction, kSignals.size()> old_actions = {};
  // For when the usual stack is full.
  std::array<std::byte, size_t{64} * 1024> stack = {};
  stack_t old_stack = {};
#endif

  void Install();
  void Uninstall();
};

namespace {

// Handlers get no parameters, so they can find the reporter only here.
std::atomic<CrashReporter::Impl*> g_reporter = nullptr;

class ReportFile {
 public:
  explicit ReportFile(const Paths& paths) {
    if (paths.file[0] == 0) return;
#ifdef _WIN32
    CreateDirectoryW(paths.parent.data(), nullptr);
    CreateDirectoryW(paths.directory.data(), nullptr);
    file_ = CreateFileW(paths.file.data(), GENERIC_WRITE, FILE_SHARE_READ,
                        nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
#else
    mkdir(paths.parent.data(), 0755);
    mkdir(paths.directory.data(), 0755);
    file_ =
        open(paths.file.data(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
#endif
  }
  ~ReportFile() {
    if (!is_open()) return;
#ifdef _WIN32
    CloseHandle(file_);
#else
    close(file_);
#endif
  }
  ReportFile(const ReportFile&) = delete;
  ReportFile& operator=(const ReportFile&) = delete;

#ifdef _WIN32
  bool is_open() const { return file_ != INVALID_HANDLE_VALUE; }
#else
  bool is_open() const { return file_ >= 0; }
  int descriptor() const { return file_; }
#endif

  void Write(std::string_view text) const {
#ifdef _WIN32
    DWORD written = 0;
    WriteFile(file_, text.data(), static_cast<DWORD>(text.size()), &written,
              nullptr);
#else
    while (!text.empty()) {
      const ssize_t written = write(file_, text.data(), text.size());
      if (written <= 0) return;
      text.remove_prefix(static_cast<size_t>(written));
    }
#endif
  }
  void WriteHex(uint64_t value) const {
    std::array<char, 18> text = {};
    auto it = text.end();
    do {
      *--it = "0123456789abcdef"[value % 16];
      value /= 16;
    } while (value > 0);
    *--it = 'x';
    *--it = '0';
    Write({&*it, static_cast<size_t>(text.end() - it)});
  }

 private:
#ifdef _WIN32
  HANDLE file_ = INVALID_HANDLE_VALUE;
#else
  int file_ = -1;
#endif
};

// What is known about the crash, from the system.
struct Crash {
  std::string_view reason;
  uint64_t address = 0;           // What was accessed, if the reason has one.
  const void* context = nullptr;  // The state of the thread.
};

#ifdef _WIN32

void WriteAddress(const ReportFile& file, uint64_t address) {
  file.WriteHex(address);
  HMODULE module = nullptr;
  std::array<char, MAX_PATH> name = {};
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                             GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(address), &module) != 0 &&
      GetModuleFileNameA(module, name.data(), static_cast<DWORD>(name.size())) >
          0) {
    std::string_view text = name.data();
    text.remove_prefix(text.rfind('\\') + 1);
    file.Write("  ");
    file.Write(text);
    file.Write(" + ");
    file.WriteHex(address - reinterpret_cast<uint64_t>(module));
  }
  file.Write("\n");
}

void WriteStack(const ReportFile& file, const void* context) {
  CONTEXT state = {};
  if (context) {
    state = *static_cast<const CONTEXT*>(context);
  } else {
    RtlCaptureContext(&state);
  }
  for (int i = 0; i < kMaxFrames && state.Rip != 0; ++i) {
    WriteAddress(file, state.Rip);
    DWORD64 base = 0;
    const PRUNTIME_FUNCTION function =
        RtlLookupFunctionEntry(state.Rip, &base, nullptr);
    if (function) {
      void* data = nullptr;
      DWORD64 frame = 0;
      RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, state.Rip, function, &state,
                       &data, &frame, nullptr);
    } else if (i == 0) {
      // A call of a function that is not there. The stack has who called it.
      state.Rip = *reinterpret_cast<const DWORD64*>(state.Rsp);
      state.Rsp += sizeof(DWORD64);
    } else {
      return;
    }
  }
}

#else

#ifdef __APPLE__

// backtrace does not find the stack of the program from that of the handler.
// Each frame begins with the address of the one before it, and then where to
// return to. NOLINTBEGIN(performance-no-int-to-ptr): addresses are all it has.
int FollowFrames(const ucontext_t& context,
                 std::array<void*, kMaxFrames>& frames) {
  const auto& state = context.uc_mcontext->__ss;
  frames[0] = reinterpret_cast<void*>(arm_thread_state64_get_pc(state));
  // A function that calls no others has no frame.
  frames[1] = reinterpret_cast<void*>(arm_thread_state64_get_lr(state));
  const pthread_t thread = pthread_self();
  const auto top =
      reinterpret_cast<uintptr_t>(pthread_get_stackaddr_np(thread));
  uintptr_t last = top - pthread_get_stacksize_np(thread);
  uintptr_t frame = arm_thread_state64_get_fp(state);
  size_t count = 2;
  while (count < frames.size() && frame > last && frame % 16 == 0 &&
         frame <= top - 2 * sizeof(uintptr_t)) {
    const auto* const values = reinterpret_cast<const uintptr_t*>(frame);
    if (values[1] == 0) break;
    frames[count++] = reinterpret_cast<void*>(values[1]);
    last = frame;
    frame = values[0];
  }
  return static_cast<int>(count);
}
// NOLINTEND(performance-no-int-to-ptr)

#endif

void WriteStack(const ReportFile& file, const void* context) {
  std::array<void*, kMaxFrames> frames = {};
  int count = 0;
#ifdef __APPLE__
  count = FollowFrames(*static_cast<const ucontext_t*>(context), frames);
#else
  (void)context;  // backtrace finds its way through the handler.
  count = backtrace(frames.data(), kMaxFrames);
#endif
  backtrace_symbols_fd(frames.data(), count, file.descriptor());
}

#endif

void WriteReport(CrashReporter::Impl& impl, const Crash& crash) {
  const ReportFile file(impl.paths[impl.current.load()]);
  if (!file.is_open()) return;
  file.Write(impl.header);
  file.Write("Reason: ");
  file.Write(crash.reason);
  if (crash.address != 0) {
    file.Write(" at ");
    file.WriteHex(crash.address);
  }
  file.Write("\n");
  if (const size_t size = impl.reason_size.load(); size > 0) {
    file.Write({impl.reason.data(), size});
    file.Write("\n");
  }
  file.Write("\nStack:\n");
  WriteStack(file, crash.context);
  file.Write("\nLog:\n");
  impl.log.Visit([&](std::string_view text) { file.Write(text); });
}

// Only the first crash counts. Other threads wait until its report is there,
// because they would end the program.
void Report(CrashReporter::Impl& impl, const Crash& crash) {
  if (!impl.has_crashed.exchange(true)) {
    WriteReport(impl, crash);
    impl.is_done = true;
    return;
  }
  for (int i = 0; i < 100 && !impl.is_done; ++i) {
#ifdef _WIN32
    Sleep(20);
#else
    usleep(20'000);
#endif
  }
}

// Called when memory may still be in order, unlike the handlers below.
void KeepReason(std::string_view text) {
  CrashReporter::Impl* const impl = g_reporter.load();
  if (!impl || impl->reason_size.load() > 0) return;
  const size_t size = std::min(text.size(), impl->reason.size());
  std::ranges::copy(text.substr(0, size), impl->reason.begin());
  impl->reason_size = size;
}

[[noreturn]] void OnTerminate() {
  std::terminate_handler next = nullptr;
  if (const CrashReporter::Impl* const impl = g_reporter.load()) {
    next = impl->old_terminate;
  }
  if (const std::exception_ptr error = std::current_exception()) {
    try {
      std::rethrow_exception(error);
    } catch (const std::exception& exception) {
      KeepReason(exception.what());
    } catch (...) {
      KeepReason("an exception of an unknown type");
    }
  }
  if (next) next();  // Usually prints this, and ends the program.
  std::abort();
}

#ifdef _WIN32

// How the Microsoft compiler throws C++ exceptions.
constexpr DWORD kCppException = 0xE06D7363;

std::string_view NameOf(DWORD code) {
  switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:
      return "access violation";
    case EXCEPTION_STACK_OVERFLOW:
      return "stack overflow";
    case EXCEPTION_ILLEGAL_INSTRUCTION:
      return "illegal instruction";
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
      return "division by zero";
    default:
      return "exception";
  }
}

LONG WINAPI OnException(EXCEPTION_POINTERS* info) {
  CrashReporter::Impl* const impl = g_reporter.load();
  const LPTOP_LEVEL_EXCEPTION_FILTER next = impl ? impl->old_filter : nullptr;
  const EXCEPTION_RECORD& record = *info->ExceptionRecord;
  // Those end in OnTerminate, which knows what they say.
  const bool is_cpp = record.ExceptionCode == kCppException && next;
  if (impl && !is_cpp) {
    const bool has_address =
        record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION &&
        record.NumberParameters > 1;
    Report(*impl, {.reason = NameOf(record.ExceptionCode),
                   .address = has_address ? record.ExceptionInformation[1] : 0,
                   .context = info->ContextRecord});
  }
  return next ? next(info) : EXCEPTION_CONTINUE_SEARCH;
}

void OnAbort(int /*signal*/) {
  if (CrashReporter::Impl* const impl = g_reporter.load()) {
    Report(*impl, {.reason = "abort"});
  }
}

#else

std::string_view NameOf(int signal) {
  switch (signal) {
    case SIGSEGV:
      return "SIGSEGV, memory that is not there";
    case SIGBUS:
      return "SIGBUS, memory that is not there";
    case SIGILL:
      return "SIGILL, illegal instruction";
    case SIGFPE:
      return "SIGFPE, wrong calculation";
    case SIGABRT:
      return "SIGABRT, abort";
    default:
      return "signal";
  }
}

// The system defines the types. NOLINTNEXTLINE(misc-const-correctness)
void OnSignal(int signal, siginfo_t* info, void* context) {
  if (CrashReporter::Impl* const impl = g_reporter.load()) {
    const bool has_address = signal == SIGSEGV || signal == SIGBUS;
    Report(*impl,
           {.reason = NameOf(signal),
            .address =
                has_address ? reinterpret_cast<uintptr_t>(info->si_addr) : 0,
            .context = context});
  }
  // The program ends as if there had been no handler, once this returns.
  struct sigaction action = {};
  action.sa_handler = SIG_DFL;
  sigaction(signal, &action, nullptr);
  raise(signal);
}

#endif

}  // namespace

void CrashReporter::Impl::Install() {
  old_terminate = std::set_terminate(OnTerminate);
  SetCheckObserver(KeepReason);
#ifdef _WIN32
  // Room for the handler when the stack is full.
  ULONG bytes = ULONG{64} * 1024;
  SetThreadStackGuarantee(&bytes);
  old_filter = SetUnhandledExceptionFilter(OnException);
  old_abort = std::signal(SIGABRT, OnAbort);
#else
  // The first call loads a library, which a handler must not do.
  std::array<void*, 1> frame = {};
  backtrace(frame.data(), 1);
  stack_t new_stack = {};
  new_stack.ss_sp = stack.data();
  new_stack.ss_size = stack.size();
  sigaltstack(&new_stack, &old_stack);
  struct sigaction action = {};
  action.sa_sigaction = OnSignal;
  action.sa_flags = SA_SIGINFO | SA_ONSTACK;
  sigfillset(&action.sa_mask);
  for (size_t i = 0; i < kSignals.size(); ++i) {
    sigaction(kSignals[i], &action, &old_actions[i]);
  }
#endif
}

void CrashReporter::Impl::Uninstall() {
#ifdef _WIN32
  SetUnhandledExceptionFilter(old_filter);
  std::signal(SIGABRT, old_abort);
#else
  for (size_t i = 0; i < kSignals.size(); ++i) {
    sigaction(kSignals[i], &old_actions[i], nullptr);
  }
  sigaltstack(&old_stack, nullptr);
#endif
  SetCheckObserver(nullptr);
  std::set_terminate(old_terminate);
}

StatusOr<std::shared_ptr<CrashReporter>> CrashReporter::Create(
    const std::filesystem::path& directory, std::string_view program) {
#ifdef MOENGINE_HAS_SANITIZER
  (void)directory;
  (void)program;
  return Status(StatusCode::kUnimplemented, "a sanitizer reports crashes");
#else
  const auto now = std::chrono::floor<std::chrono::seconds>(
      std::chrono::system_clock::now());
  auto impl = std::make_unique<Impl>();
  impl->file_name = std::format("crash-{:%Y-%m-%d_%H-%M-%S}.txt", now);
  impl->header = std::format("{}\nStarted: {:%FT%T}Z\n", program, now);
#ifdef __APPLE__
  // For `atos -l`.
  impl->header +=
      std::format("Load address: {:#x}\n",
                  reinterpret_cast<uintptr_t>(_dyld_get_image_header(0)));
#endif
  Impl* expected = nullptr;
  if (!g_reporter.compare_exchange_strong(expected, impl.get())) {
    return Status(StatusCode::kAlreadyExists, "there is a crash reporter");
  }
  impl->Install();
  std::shared_ptr<CrashReporter> reporter(new CrashReporter(std::move(impl)));
  reporter->SetDirectory(directory);
  return reporter;
#endif
}

CrashReporter::CrashReporter(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}

CrashReporter::~CrashReporter() {
  impl_->Uninstall();
  g_reporter = nullptr;
}

void CrashReporter::Write(const LogEntry& entry) {
  impl_->log.Add(FormatLogText(entry));
  impl_->log.Add("\n");
}

std::filesystem::path CrashReporter::path() const {
  const std::scoped_lock lock(impl_->mutex);
  return impl_->paths[impl_->current.load()].file.data();
}

void CrashReporter::SetDirectory(const std::filesystem::path& directory) {
  const std::scoped_lock lock(impl_->mutex);
  const size_t next = 1 - impl_->current.load();
  Paths& paths = impl_->paths[next];
  const std::filesystem::path file = directory / impl_->file_name;
  if (!directory.empty() && file.native().size() < kMaxPath) {
    Copy(directory.parent_path(), paths.parent);
    Copy(directory, paths.directory);
    Copy(file, paths.file);
  } else {
    paths.file[0] = 0;  // No report.
  }
  impl_->current = next;
}

}  // namespace moengine
