// MO_CHECK: assertions for programmer errors. Active in every build type.
//
// Never use these for conditions that a file, script, user or device can
// cause. Return a Status for those.

#ifndef MOENGINE_CORE_CHECK_H_
#define MOENGINE_CORE_CHECK_H_

#include <string_view>

namespace moengine::internal {

// Prints the failure to stderr and aborts.
[[noreturn]] void CheckFailed(const char* file, int line,
                              std::string_view condition,
                              std::string_view message);

}  // namespace moengine::internal

// Aborts with `message` if `condition` is false.
#define MO_CHECK(condition, message)                                    \
  do {                                                                  \
    if (!(condition)) [[unlikely]] {                                    \
      ::moengine::internal::CheckFailed(__FILE__, __LINE__, #condition, \
                                        (message));                     \
    }                                                                   \
  } while (false)

#endif  // MOENGINE_CORE_CHECK_H_
