// Crashes as its first argument says, with reports in the directory of the
// second one. See crash_reporter_test.cc. If it does not crash, it returns 0 or
// more than 100, which no crash does: on Windows, abort returns 3.

#include <cstdint>
#include <cstdlib>
#include <format>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

#include "moengine/core/check.h"
#include "moengine/core/file_system.h"
#include "moengine/core/log.h"
#include "moengine/platform/crash_reporter.h"

namespace {

void WriteToNowhere() {
  // Not null, because compilers know that nothing is there.
  static const volatile uintptr_t address = 0x10;
  // NOLINTNEXTLINE(performance-no-int-to-ptr)
  *reinterpret_cast<volatile int*>(address) = 1;
}

int Recurse(const volatile int* last) {
  const volatile char space[1000] = {};
  const volatile int value = *last + space[500];
  return value < 0 ? 0 : Recurse(&value) + value;
}

void Crash(std::string_view how) {
  const volatile int zero = 0;
  if (how == "memory") WriteToNowhere();
  if (how == "stack") std::exit(Recurse(&zero) > 0 ? 101 : 102);
  if (how == "check") MO_CHECK(zero == 1, "zero is not one");
  if (how == "abort") std::abort();
  if (how == "exception") throw std::runtime_error("what it says");
  if (how == "thread") std::thread(WriteToNowhere).join();
  // Two at once give one report.
  if (how == "threads") {
    std::thread other(WriteToNowhere);
    WriteToNowhere();
    other.join();
  }
}

}  // namespace

// Exceptions must not be caught here.
// NOLINTNEXTLINE(bugprone-exception-escape, misc-const-correctness)
int main(int argc, char** argv) {
  if (argc != 3) return 103;
#ifdef _WIN32
  // Nobody would close a message.
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
  _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
  moengine::Logger logger;
  const auto reporter = moengine::CrashReporter::Create(
      moengine::PathFromUtf8(argv[2]), "crash program 1.2");
  if (!reporter.ok()) {
    std::cerr << reporter.status() << "\n";
    return 104;
  }
  logger.AddSink(*reporter);
  // More than it keeps.
  for (int i = 0; i < 2000; ++i) {
    logger.Info("test", std::format("entry {}", i));
  }
  Crash(argv[1]);
  return 0;
}
