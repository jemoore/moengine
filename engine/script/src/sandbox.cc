// What scripts can use of Lua's own library, and how long.

#include <algorithm>
#include <array>
#include <chrono>
#include <string>
#include <string_view>

#include "lua_stack.h"

namespace moengine {
namespace {

// ---- Instructions ----------------------------------------------------------

constexpr uint64_t kInstructionsPerCount = 1000;

int CountStep(const VmState& state) {
  return static_cast<int>(
      std::clamp<uint64_t>(state.instruction_limit, 1, kInstructionsPerCount));
}

StatusOr<int> RememberLimitMessage(lua_State* lua) {
  StateOf(lua).limit_message = ReadString(lua, -1).value_or("");
  return 0;
}

void OnCount(lua_State* lua, lua_Debug* /*info*/) {
  VmState& state = StateOf(lua);
  if (!state.out_of_time) {
    const int step = CountStep(state);
    state.instructions += static_cast<uint64_t>(step);
    if (state.instructions < state.instruction_limit &&
        std::chrono::steady_clock::now() < state.deadline) {
      return;
    }
    state.out_of_time = true;
    // A library function has no line, so name that of the script that called
    // it.
    lua_Debug function;
    int level = 0;
    while (lua_getstack(lua, level, &function) != 0 &&
           lua_getinfo(lua, "l", &function) != 0 && function.currentline < 0) {
      ++level;
    }
    luaL_where(lua, level);
    lua_pushliteral(lua, "the script runs too long; is there an endless loop?");
    lua_concat(lua, 2);
    RunSafely<RememberLimitMessage>(lua);
    lua_pop(lua, 1);
  }
  // The script can catch the error. Then the next instruction raises it again,
  // until nothing is left that could catch it. This ends coroutines for good,
  // and the next call from C++ sets the count of the main program again.
  lua_sethook(lua, &OnCount, LUA_MASKCOUNT, 1);
  lua_pushliteral(lua, "the script runs too long");
  lua_error(lua);
}

// ---- Replaced functions ----------------------------------------------------
// Those that raise errors themselves have no objects with destructors.

// load(chunk, name, mode, environment) without bytecode, which Lua does not
// check. The original is an upvalue.
int LoadText(lua_State* lua) {
  const bool has_environment = !lua_isnone(lua, 4);
  lua_settop(lua, 4);
  if (!has_environment) lua_settop(lua, 3);
  lua_pushliteral(lua, "t");
  lua_replace(lua, 3);
  lua_pushvalue(lua, lua_upvalueindex(1));
  lua_insert(lua, 1);
  lua_call(lua, lua_gettop(lua) - 1, LUA_MULTRET);
  return lua_gettop(lua);
}

// xpcall(function, handler, ...). Lua's own version runs the handler before it
// leaves the function, and does not count its instructions in some cases. Here
// it runs afterwards, which is the same to scripts, as they cannot look at the
// stack.
int FinishProtectedCall(lua_State* lua, int status, lua_KContext /*context*/) {
  // The handler is at 1, true at 2, and the results or the error follow.
  if (status == LUA_OK || status == LUA_YIELD) return lua_gettop(lua) - 1;
  lua_pushvalue(lua, 1);
  lua_insert(lua, -2);
  lua_pcall(lua, 1, 1, 0);  // If it fails too, that is the message.
  lua_pushboolean(lua, 0);
  lua_insert(lua, -2);
  return 2;
}

int ProtectedCall(lua_State* lua) {
  luaL_checkany(lua, 1);
  luaL_checktype(lua, 2, LUA_TFUNCTION);
  // From function, handler, ... to handler, true, function, ...
  lua_pushvalue(lua, 1);
  lua_insert(lua, 3);
  lua_pushboolean(lua, 1);
  lua_replace(lua, 1);
  lua_pushvalue(lua, 2);
  lua_insert(lua, 1);
  lua_remove(lua, 3);
  const int status = lua_pcallk(lua, lua_gettop(lua) - 3, LUA_MULTRET, 0, 0,
                                &FinishProtectedCall);
  return FinishProtectedCall(lua, status, 0);
}

// ---- Functions that could run for years without counting ----

// Far more than fits into memory.
constexpr lua_Integer kMaxRepetitions = lua_Integer{1} << 28;

// Calls the original, which is an upvalue, with all arguments.
int CallOriginal(lua_State* lua) {
  lua_pushvalue(lua, lua_upvalueindex(1));
  lua_insert(lua, 1);
  lua_call(lua, lua_gettop(lua) - 1, LUA_MULTRET);
  return lua_gettop(lua);
}

int RepeatText(lua_State* lua) {
  luaL_argcheck(lua, luaL_checkinteger(lua, 2) <= kMaxRepetitions, 2,
                "too many repetitions");
  return CallOriginal(lua);
}

int MoveElements(lua_State* lua) {
  const lua_Integer first = luaL_checkinteger(lua, 2);
  const lua_Integer last = luaL_checkinteger(lua, 3);
  // The difference may be too large for an integer.
  const double count = static_cast<double>(last) - static_cast<double>(first);
  luaL_argcheck(lua, count <= static_cast<double>(kMaxRepetitions), 3,
                "too many elements to move");
  return CallOriginal(lua);
}

// For functions that ask a table for its length.
int UseTable(lua_State* lua) {
  if (luaL_getmetafield(lua, 1, "__len") != LUA_TNIL) {
    return luaL_error(lua, "a table with __len cannot be used here");
  }
  return CallOriginal(lua);
}

// setmetatable without finalizers, which would run at any time, even in the
// middle of C++ code. The original is an upvalue.
int SetMetatable(lua_State* lua) {
  lua_settop(lua, 2);
  if (lua_istable(lua, 2)) {
    lua_pushliteral(lua, "__gc");
    if (lua_rawget(lua, 2) != LUA_TNIL) {
      return luaL_error(lua, "__gc is not supported");
    }
    lua_settop(lua, 2);
  }
  lua_pushvalue(lua, lua_upvalueindex(1));
  lua_insert(lua, 1);
  lua_call(lua, 2, 1);
  return 1;
}

// math.randomseed(number). Without a number, Lua would use the time.
int SeedRandom(lua_State* lua) {
  luaL_checknumber(lua, 1);
  lua_settop(lua, 1);
  lua_pushvalue(lua, lua_upvalueindex(1));
  lua_insert(lua, 1);
  lua_call(lua, 1, 0);
  return 0;
}

StatusOr<int> LogLine(lua_State* lua) {
  std::string place(ReadString(lua, -1).value_or(""));
  // "scripts/player.lua:12: "
  while (place.ends_with(' ') || place.ends_with(':')) place.pop_back();
  StateOf(lua).logger->Info("script", ReadString(lua, -2).value_or(""),
                            {{"at", place}});
  return 0;
}

int Print(lua_State* lua) {
  const int count = lua_gettop(lua);
  luaL_Buffer line;
  luaL_buffinit(lua, &line);
  for (int i = 1; i <= count; ++i) {
    if (i > 1) luaL_addchar(&line, ' ');
    luaL_tolstring(lua, i, nullptr);
    luaL_addvalue(&line);
  }
  luaL_pushresult(&line);
  luaL_where(lua, 1);
  return CallSafely<LogLine>(lua);
}

// ---- Modules ---------------------------------------------------------------

// Its address is the key of the results of modules in Lua's registry.
constexpr char kModuleResults = 0;

// Pushes the source of the module whose name is at 1, and the name of its file.
StatusOr<int> FindModule(lua_State* lua) {
  const std::string name(ReadString(lua, 1).value_or(""));
  const ScriptVm::ModuleLoader& load = StateOf(lua).load_module;
  const StatusOr<std::string> source =
      load ? load(name) : Status(StatusCode::kNotFound, "there are no modules");
  if (!source.ok()) {
    return source.status().WithContext("cannot load module \"" + name + "\"");
  }
  std::string file = "@" + name + ".lua";
  std::ranges::replace(file.begin() + 1, file.end() - 4, '.', '/');
  lua_pushlstring(lua, source->data(), source->size());
  lua_pushlstring(lua, file.data(), file.size());
  return 2;
}

// require(name). The upvalue is a table with the results by name, or false
// while a module runs.
int Require(lua_State* lua) {
  constexpr int kModules = lua_upvalueindex(1);
  luaL_checktype(lua, 1, LUA_TSTRING);
  lua_settop(lua, 1);
  lua_pushvalue(lua, 1);
  if (lua_rawget(lua, kModules) != LUA_TNIL) {
    if (lua_toboolean(lua, -1) != 0) return 1;
    return luaL_error(lua, "module \"%s\" requires itself",
                      lua_tostring(lua, 1));
  }
  lua_settop(lua, 1);
  if (RunSafely<FindModule>(lua) < 0) return RaiseMessage(lua);
  size_t size = 0;
  const char* const source = lua_tolstring(lua, 2, &size);
  if (luaL_loadbufferx(lua, source, size, lua_tostring(lua, 3), "t") !=
      LUA_OK) {
    return lua_error(lua);
  }
  const auto set_result = [lua] {  // To what is on top of the stack.
    lua_pushvalue(lua, 1);
    lua_insert(lua, -2);
    lua_rawset(lua, kModules);
  };
  lua_pushboolean(lua, 0);
  set_result();
  if (lua_pcall(lua, 0, 1, 0) != LUA_OK) {
    lua_pushnil(lua);  // It may work next time.
    set_result();
    return lua_error(lua);
  }
  if (lua_toboolean(lua, -1) == 0) {
    lua_pop(lua, 1);
    lua_pushboolean(lua, 1);
  }
  lua_pushvalue(lua, -1);
  set_result();
  return 1;
}

// ---- Globals ---------------------------------------------------------------

int RefuseReading(lua_State* lua) {
  return luaL_error(lua, "there is no variable \"%s\"",
                    luaL_tolstring(lua, 2, nullptr));
}

int RefuseWriting(lua_State* lua) {
  return luaL_error(lua,
                    "there is no variable \"%s\"; create it with \"local\"",
                    luaL_tolstring(lua, 2, nullptr));
}

// Replaces field `name` of the table on top by a closure of `function`, whose
// upvalue is the original.
void Wrap(lua_State* lua, const char* name, lua_CFunction function) {
  lua_getfield(lua, -1, name);
  lua_pushcclosure(lua, function, 1);
  lua_setfield(lua, -2, name);
}

void Remove(lua_State* lua, const char* name) {
  lua_pushnil(lua);
  lua_setfield(lua, -2, name);
}

}  // namespace

void StartCounting(lua_State* lua) {
  lua_sethook(lua, &OnCount, LUA_MASKCOUNT, CountStep(StateOf(lua)));
}

void OpenLibraries(lua_State* lua, uint64_t seed) {
  luaL_requiref(lua, LUA_GNAME, &luaopen_base, 1);
  for (const char* const name :
       {"dofile", "loadfile", "collectgarbage", "warn"}) {
    Remove(lua, name);
  }
  Wrap(lua, "load", &LoadText);
  Wrap(lua, "setmetatable", &SetMetatable);
  lua_pushcfunction(lua, &ProtectedCall);
  lua_setfield(lua, -2, "xpcall");
  lua_pushcfunction(lua, &Print);
  lua_setfield(lua, -2, "print");
  lua_newtable(lua);
  lua_pushvalue(lua, -1);
  lua_rawsetp(lua, LUA_REGISTRYINDEX, &kModuleResults);
  lua_pushcclosure(lua, &Require, 1);
  lua_setfield(lua, -2, "require");
  lua_pop(lua, 1);

  luaL_requiref(lua, LUA_COLIBNAME, &luaopen_coroutine, 1);
  luaL_requiref(lua, LUA_UTF8LIBNAME, &luaopen_utf8, 1);
  lua_pop(lua, 2);

  luaL_requiref(lua, LUA_TABLIBNAME, &luaopen_table, 1);
  Wrap(lua, "move", &MoveElements);
  for (const char* const name :
       {"concat", "insert", "remove", "sort", "unpack"}) {
    Wrap(lua, name, &UseTable);
  }
  lua_pop(lua, 1);

  luaL_requiref(lua, LUA_STRLIBNAME, &luaopen_string, 1);
  Remove(lua, "dump");
  Wrap(lua, "rep", &RepeatText);
  lua_pop(lua, 1);
  // All strings share a metatable. Scripts can still reach it as `string`.
  lua_pushliteral(lua, "");
  lua_getmetatable(lua, -1);
  lua_pushliteral(lua, "string");
  lua_setfield(lua, -2, "__metatable");
  lua_pop(lua, 2);

  luaL_requiref(lua, LUA_MATHLIBNAME, &luaopen_math, 1);
  lua_getfield(lua, -1, "randomseed");
  lua_pushinteger(lua, static_cast<lua_Integer>(seed));
  lua_call(lua, 1, 0);
  Wrap(lua, "randomseed", &SeedRandom);
  lua_pop(lua, 1);
}

void ForgetModules(lua_State* lua) {
  lua_rawgetp(lua, LUA_REGISTRYINDEX, &kModuleResults);
  lua_pushnil(lua);
  while (lua_next(lua, -2) != 0) {
    lua_pop(lua, 1);
    lua_pushvalue(lua, -1);
    lua_pushnil(lua);
    lua_rawset(lua, -4);
  }
  lua_pop(lua, 1);
}

void CloseGlobals(lua_State* lua) {
  lua_pushglobaltable(lua);
  lua_newtable(lua);
  lua_pushcfunction(lua, &RefuseReading);
  lua_setfield(lua, -2, "__index");
  lua_pushcfunction(lua, &RefuseWriting);
  lua_setfield(lua, -2, "__newindex");
  lua_pushliteral(lua, "protected");
  lua_setfield(lua, -2, "__metatable");
  lua_setmetatable(lua, -2);
  lua_pop(lua, 1);
}

}  // namespace moengine
