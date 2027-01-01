// Finds texts in scripts without running them.

#ifndef MOENGINE_EDITOR_SRC_LUA_STRINGS_H_
#define MOENGINE_EDITOR_SRC_LUA_STRINGS_H_

#include <string>
#include <string_view>
#include <vector>

namespace moengine {

// The values of all string literals in `source`, in order. Comments are left
// out. The source should be valid Lua; otherwise, some may be missing.
std::vector<std::string> LuaStrings(std::string_view source);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_LUA_STRINGS_H_
