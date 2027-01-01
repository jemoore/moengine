// Where programs keep what belongs to a user.

#ifndef MOENGINE_PLATFORM_USER_DIRECTORY_H_
#define MOENGINE_PLATFORM_USER_DIRECTORY_H_

#include <filesystem>
#include <string_view>

#include "moengine/core/status.h"

namespace moengine {

// The directory of a program for the current user, which is created if it does
// not exist. `name` must be a file name, see FileNameFor.
//
//   Windows  %APPDATA%\<name>
//   macOS    ~/Library/Application Support/<name>
//   Linux    $XDG_DATA_HOME/<name>, or ~/.local/share/<name>
StatusOr<std::filesystem::path> UserDirectory(std::string_view name);

}  // namespace moengine

#endif  // MOENGINE_PLATFORM_USER_DIRECTORY_H_
