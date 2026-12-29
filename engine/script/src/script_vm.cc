#include "moengine/script/script_vm.h"

#include <array>
#include <chrono>
#include <cstdlib>
#include <format>
#include <optional>
#include <utility>

#include "lua_stack.h"
#include "moengine/core/check.h"

namespace moengine {
namespace {

// See lua_Alloc in Lua's manual.
void* Allocate(void* user, void* memory, size_t old_size, size_t new_size) {
  VmState& state = *static_cast<VmState*>(user);
  if (!memory) old_size = 0;  // It is a type in this case.
  if (new_size == 0) {
    std::free(memory);
    state.memory_used -= old_size;
    return nullptr;
  }
  const size_t used = state.memory_used - old_size + new_size;
  if (state.limit_memory && new_size > old_size && used > state.memory_limit) {
    return nullptr;  // Lua collects garbage and tries again.
  }
  void* const result = std::realloc(memory, new_size);
  // An error would skip destructors now. See lua_stack.h.
  MO_CHECK(result || state.limit_memory, "out of memory");
  if (result) state.memory_used = used;
  return result;
}

int OnPanic(lua_State* lua) {
  MO_CHECK(false, ReadString(lua, -1).value_or("an error outside of a call"));
  return 0;
}

// Turns an error into text, and adds how the script got there.
int DescribeError(lua_State* lua) {
  const char* message = lua_tostring(lua, 1);
  if (!message) {
    message = luaL_callmeta(lua, 1, "__tostring") != 0 &&
                      lua_type(lua, -1) == LUA_TSTRING
                  ? lua_tostring(lua, -1)
                  : lua_pushfstring(lua, "an error that is a %s",
                                    luaL_typename(lua, 1));
  }
  luaL_traceback(lua, lua, message, 1);
  return 1;
}

StatusOr<int> CallRegistered(lua_State* lua) {
  const auto& info = *static_cast<const ScriptFunctionInfo*>(
      lua_touserdata(lua, lua_upvalueindex(1)));
  const auto given = static_cast<size_t>(lua_gettop(lua));
  const size_t count = info.parameters.size();
  if (given > count) {
    return Status(StatusCode::kInvalidArgument,
                  std::format("{} takes at most {} arguments, not {}",
                              info.FullName(), count, given));
  }
  std::array<ScriptValue, kMaxScriptParameters> arguments;
  for (size_t i = 0; i < given; ++i) {
    StatusOr<ScriptValue> argument = ReadValue(lua, static_cast<int>(i) + 1);
    if (!argument.ok()) {
      return argument.status()
          .WithContext(
              std::format("argument {} ({})", i + 1, info.parameters[i].name))
          .WithContext(info.FullName());
    }
    arguments[i] = *std::move(argument);
  }
  const StatusOr<ScriptValue> result =
      info.call(std::span(arguments).first(count));
  if (!result.ok()) return result.status().WithContext(info.FullName());
  MO_RETURN_IF_ERROR(PushValue(lua, *result).WithContext(info.FullName()));
  return 1;
}

}  // namespace

class ScriptVm::Impl {
 public:
  Impl(const FunctionRegistry& functions, Options options) {
    MO_CHECK(options.logger, "a logger is required");
    state_.logger = options.logger;
    state_.functions = &functions;
    state_.load_module = std::move(options.load_module);
    state_.memory_limit = options.memory_limit;
    state_.instruction_limit = options.instruction_limit;
    state_.time_limit = options.time_limit;
    state_.alive = std::make_shared<VmState*>(&state_);

    lua_State* const lua = lua_newstate(&Allocate, &state_);
    MO_CHECK(lua, "out of memory");
    *static_cast<VmState**>(lua_getextraspace(lua)) = &state_;
    state_.lua = lua;
    lua_atpanic(lua, &OnPanic);
    OpenLibraries(lua, options.seed);
    OpenBoxes(lua);
    for (const auto& [name, info] : functions.functions()) {
      PushModule(lua, info.module);
      lua_pushlstring(lua, info.name.data(), info.name.size());
      // The registry outlives this, and std::map does not move its elements.
      lua_pushlightuserdata(lua, const_cast<ScriptFunctionInfo*>(&info));
      lua_pushcclosure(lua, &CallSafely<CallRegistered>, 1);
      lua_rawset(lua, -3);
      lua_pop(lua, 1);
    }
    for (const auto& [name, info] : functions.constants()) {
      PushModule(lua, info.module);
      lua_pushlstring(lua, info.name.data(), info.name.size());
      const Status status = PushValue(lua, info.value);
      MO_CHECK(status.ok(), status.ToString());
      lua_rawset(lua, -3);
      lua_pop(lua, 1);
    }
    for (const auto& [name, info] : functions.properties()) {
      PushModule(lua, info.module);
      lua_pop(lua, 1);
    }
    CloseGlobals(lua);
  }

  ~Impl() {
    state_.alive.reset();
    lua_close(state_.lua);
  }
  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  StatusOr<ScriptValue> Run(std::string_view source, std::string_view name) {
    MO_RETURN_IF_ERROR(PushChunk(source, name));
    return Execute(0);
  }

  StatusOr<ScriptFunction> Load(std::string_view source,
                                std::string_view name) {
    MO_RETURN_IF_ERROR(PushChunk(source, name));
    const StatusOr<ScriptValue> value = ReadValue(state_.lua, -1);
    lua_pop(state_.lua, 1);
    MO_RETURN_IF_ERROR(value.status());
    return std::get<ScriptFunction>(*value);
  }

  StatusOr<ScriptValue> Call(const ScriptFunction& function,
                             std::span<const ScriptValue> arguments) {
    lua_State* const lua = state_.lua;
    const auto count = static_cast<int>(arguments.size());
    MO_RETURN_IF_ERROR(MakeRoom(count + 1));
    lua_rawgeti(lua, LUA_REGISTRYINDEX, *function.reference());
    for (int i = 0; i < count; ++i) {
      const Status status = PushValue(lua, arguments[static_cast<size_t>(i)]);
      if (!status.ok()) {
        lua_pop(lua, i + 1);
        return status;
      }
    }
    return Execute(count);
  }

  void ForgetModules() { moengine::ForgetModules(state_.lua); }

  size_t memory_used() const { return state_.memory_used; }

 private:
  Status MakeRoom(int count) {
    // Each level needs much more of the program's stack than a call inside of
    // Lua, which has a limit of its own.
    constexpr int kMaxDepth = 16;
    if (state_.depth >= kMaxDepth) {
      return Status(StatusCode::kResourceExhausted, "too many nested calls");
    }
    constexpr int kForMessages = 10;
    if (lua_checkstack(state_.lua, count + kForMessages) != 0) {
      return OkStatus();
    }
    return Status(StatusCode::kResourceExhausted, "too many nested calls");
  }

  // Compiles a file, and pushes it as a function.
  Status PushChunk(std::string_view source, std::string_view name) {
    lua_State* const lua = state_.lua;
    MO_RETURN_IF_ERROR(MakeRoom(1));
    const std::string chunk = "@" + std::string(name);
    const bool previous = std::exchange(state_.limit_memory, true);
    const int result =
        luaL_loadbufferx(lua, source.data(), source.size(), chunk.c_str(), "t");
    state_.limit_memory = previous;
    return result == LUA_OK ? OkStatus() : PopError(result);
  }

  // Calls the function below `count` arguments, and takes all of them off.
  StatusOr<ScriptValue> Execute(int count) {
    lua_State* const lua = state_.lua;
    const int handler = lua_gettop(lua) - count;
    lua_pushcfunction(lua, &DescribeError);
    lua_insert(lua, handler);
    if (state_.depth == 0) {
      state_.instructions = 0;
      state_.deadline = std::chrono::steady_clock::now() + state_.time_limit;
      state_.out_of_time = false;
      state_.limit_message = "the script runs too long";
      StartCounting(lua);
    }
    ++state_.depth;
    const bool previous = std::exchange(state_.limit_memory, true);
    const int result = lua_pcall(lua, count, 1, handler);
    state_.limit_memory = previous;
    --state_.depth;
    lua_remove(lua, handler);
    // Even if the script caught it.
    if (state_.out_of_time) {
      lua_pop(lua, 1);
      return Status(StatusCode::kResourceExhausted, state_.limit_message);
    }
    if (result != LUA_OK) return PopError(result);
    StatusOr<ScriptValue> value = ReadValue(lua, -1);
    lua_pop(lua, 1);
    if (!value.ok()) return value.status().WithContext("the result");
    return value;
  }

  Status PopError(int result) {
    lua_State* const lua = state_.lua;
    std::string message(ReadString(lua, -1).value_or("unknown error"));
    lua_pop(lua, 1);
    if (result == LUA_ERRMEM) {
      return Status(StatusCode::kResourceExhausted,
                    std::format("the scripts use more than {} MB of memory",
                                state_.memory_limit >> 20));
    }
    return Status(StatusCode::kFailedPrecondition, std::move(message));
  }

  VmState state_;
};

ScriptVm::ScriptVm(const FunctionRegistry& functions, Options options)
    : impl_(std::make_unique<Impl>(functions, std::move(options))) {}

ScriptVm::~ScriptVm() = default;

StatusOr<ScriptValue> ScriptVm::Run(std::string_view source,
                                    std::string_view name) {
  return impl_->Run(source, name);
}

StatusOr<ScriptFunction> ScriptVm::Load(std::string_view source,
                                        std::string_view name) {
  return impl_->Load(source, name);
}

StatusOr<ScriptValue> ScriptVm::Call(const ScriptFunction& function,
                                     std::span<const ScriptValue> arguments) {
  return impl_->Call(function, arguments);
}

void ScriptVm::ForgetModules() { impl_->ForgetModules(); }

size_t ScriptVm::memory_used() const { return impl_->memory_used(); }

}  // namespace moengine
