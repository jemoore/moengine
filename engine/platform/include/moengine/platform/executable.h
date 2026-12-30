// Where this program is.

#ifndef MOENGINE_PLATFORM_EXECUTABLE_H_
#define MOENGINE_PLATFORM_EXECUTABLE_H_

#include <filesystem>

#include "moengine/core/status.h"

namespace moengine {

// The directory of the running program, with the files that came with it. Not
// necessarily the current directory.
StatusOr<std::filesystem::path> ExecutableDirectory();

}  // namespace moengine

#endif  // MOENGINE_PLATFORM_EXECUTABLE_H_
