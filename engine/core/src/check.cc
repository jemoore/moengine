#include "moengine/core/check.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace moengine {
namespace {

std::atomic<CheckObserver> g_observer = nullptr;

}  // namespace

void SetCheckObserver(CheckObserver observer) { g_observer = observer; }

namespace internal {

void CheckFailed(const char* file, int line, std::string_view condition,
                 std::string_view message) {
  // Without allocating memory, which may be why this has failed.
  std::array<char, 1024> text = {};
  std::snprintf(text.data(), text.size(), "%s:%d: check failed: %.*s: %.*s",
                file, line, static_cast<int>(condition.size()),
                condition.data(), static_cast<int>(message.size()),
                message.data());
  std::fprintf(stderr, "%s\n", text.data());
  std::fflush(stderr);
  if (const CheckObserver observer = g_observer.load()) observer(text.data());
  std::abort();
}

}  // namespace internal
}  // namespace moengine
