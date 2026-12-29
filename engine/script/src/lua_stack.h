// Moves values between C++ and Lua's stack.
//
// Lua reports errors with longjmp, which skips the destructors of C++ objects.
// Therefore:
//
//  1. A function that Lua calls and that can raise an error has no objects with
//     destructors. It leaves the work to another one that never raises, and
//     then calls lua_error itself. See CallSafely.
//  2. While C++ code works on the stack, running out of memory is no error: the
//     limit does not apply, and if the system has no more, the program ends.
//     The limit applies again as soon as the script continues.
//  3. C++ code never calls anything of Lua that can raise for another reason,
//     such as lua_gettable, luaL_check... or lua_tolstring on a number.

#ifndef MOENGINE_SCRIPT_SRC_LUA_STACK_H_
#define MOENGINE_SCRIPT_SRC_LUA_STACK_H_

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/script/function_registry.h"
#include "moengine/script/script_value.h"
#include "moengine/script/script_vm.h"

#ifdef _MSC_VER
#define MOENGINE_NOINLINE __declspec(noinline)
#else
#define MOENGINE_NOINLINE __attribute__((noinline))
#endif

namespace moengine {

// The types that Lua sees as userdata.
enum class BoxKind : uint8_t {
  kVec2,
  kVec3,
  kVec4,
  kQuat,
  kColor,
  kEntity,
  kComponent
};
inline constexpr size_t kBoxKindCount = 7;

struct VmState {
  // The state of the main program, or of the coroutine that runs now.
  lua_State* lua = nullptr;
  Logger* logger = nullptr;
  const FunctionRegistry* functions = nullptr;
  ScriptVm::ModuleLoader load_module;

  size_t memory_used = 0;
  size_t memory_limit = 0;
  bool limit_memory = false;  // Only while a script runs.

  uint64_t instructions = 0;  // Since the call from C++.
  uint64_t instruction_limit = 0;
  std::chrono::steady_clock::duration time_limit = {};
  std::chrono::steady_clock::time_point deadline;
  bool out_of_time = false;   // One of the two limits was reached.
  std::string limit_message;  // Where that was.
  int depth = 0;              // Of calls from C++.

  std::array<const void*, kBoxKindCount> metatables = {};
  // Expires before Lua ends, so that ScriptFunctions notice.
  std::shared_ptr<VmState*> alive;
};

inline VmState& StateOf(lua_State* lua) {
  return **static_cast<VmState**>(lua_getextraspace(lua));
}

// While this exists, C++ code works on the stack. See above.
class CppScope {
 public:
  explicit CppScope(lua_State* lua)
      : state_(StateOf(lua)),
        previous_lua_(state_.lua),
        previous_limit_(state_.limit_memory) {
    state_.lua = lua;
    state_.limit_memory = false;
  }
  ~CppScope() {
    state_.lua = previous_lua_;
    state_.limit_memory = previous_limit_;
  }
  CppScope(const CppScope&) = delete;
  CppScope& operator=(const CppScope&) = delete;

 private:
  VmState& state_;
  lua_State* const previous_lua_;
  const bool previous_limit_;
};

// Runs `function(lua)`, which returns StatusOr<int>, the number of results that
// it has pushed. Returns that, or pushes a message and returns -1.
//
// Must not become part of its caller. On Windows, errors of Lua look for
// objects to destroy, and Visual C++ assumes that C functions do not raise any.
// It could then destroy the objects from here again.
template <auto function>
MOENGINE_NOINLINE int RunSafely(lua_State* lua) {
  const CppScope scope(lua);
  const StatusOr<int> results = function(lua);
  if (results.ok()) return *results;
  const std::string& message = results.status().message();
  lua_pushlstring(lua, message.data(), message.size());
  return -1;
}

// Raises an error with the message on top of the stack, at the line that called
// the current function. Does not return, but Lua's functions do not say so.
int RaiseMessage(lua_State* lua);

// A function for Lua. If `function` fails, the script gets an error.
template <auto function>
int CallSafely(lua_State* lua) {
  const int results = RunSafely<function>(lua);
  return results >= 0 ? results : RaiseMessage(lua);
}

// These need a CppScope.

// Fails for values that C++ cannot use, such as coroutines, and for tables that
// contain themselves.
StatusOr<ScriptValue> ReadValue(lua_State* lua, int index);
// Pushes it. Fails, without pushing anything, if it is nested too deeply.
Status PushValue(lua_State* lua, const ScriptValue& value);

// The text at `index`, or nothing if it is not a string.
std::optional<std::string_view> ReadString(lua_State* lua, int index);

// Creates the metatables of userdata.
void OpenBoxes(lua_State* lua);

// Pushes the table with the functions of a module or type, which it creates as
// a global variable if necessary.
void PushModule(lua_State* lua, std::string_view name);

// Counts instructions, and stops the script at the limit. Starts in `lua` and
// the coroutines that it creates.
void StartCounting(lua_State* lua);

// Opens the safe part of Lua's library.
void OpenLibraries(lua_State* lua, uint64_t seed);
void ForgetModules(lua_State* lua);
// Makes using a global variable that does not exist an error. Call this last.
void CloseGlobals(lua_State* lua);

}  // namespace moengine

#endif  // MOENGINE_SCRIPT_SRC_LUA_STACK_H_
