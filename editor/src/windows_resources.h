// Gives programs for Windows an icon and a name, on any system.

#ifndef MOENGINE_EDITOR_SRC_WINDOWS_RESOURCES_H_
#define MOENGINE_EDITOR_SRC_WINDOWS_RESOURCES_H_

#include <string>
#include <string_view>
#include <vector>

#include "icons.h"
#include "moengine/core/status.h"

namespace moengine {

struct WindowsResources {
  std::vector<IconImage> icon;  // May be empty.
  // What Windows shows about the program. UTF-8.
  std::string name;
  std::string version;
  std::string file_name;  // Such as "Tetris.exe".
  // XML that says how Windows has to treat the program.
  std::string manifest;
};

// Returns a copy of `program`, a file for 64-bit Windows, with these resources
// instead of its own. Takes away a signature, which would no longer be valid.
// Fails if the program is damaged.
StatusOr<std::string> SetWindowsResources(std::string_view program,
                                          const WindowsResources& resources);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_WINDOWS_RESOURCES_H_
