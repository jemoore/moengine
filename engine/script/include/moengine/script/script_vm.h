// Runs Lua code that cannot harm the program that it runs in.

#ifndef MOENGINE_SCRIPT_SCRIPT_VM_H_
#define MOENGINE_SCRIPT_SCRIPT_VM_H_

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <span>
#include <string>
#include <string_view>

#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/script/function_registry.h"
#include "moengine/script/script_value.h"

namespace moengine {

// One Lua state. Scripts can use the functions of a FunctionRegistry and the
// safe part of Lua's library. They cannot reach files, other programs or the
// memory of this one, use more memory than allowed, or run forever.
//
// Everything is the same in each run: random numbers start from Options::seed,
// and so does the order in which `pairs` visits names. Only the order of keys
// that are tables or functions is not, nor are the addresses in their texts.
//
// One thing can still take long: searching a long text for a pattern with many
// repetitions. The limits only apply when it is done.
//
// Global variables do not exist, because they would hide mistakes: using one
// that was never declared is an error. Modules share data instead.
//
// Not thread-safe.
class ScriptVm {
 public:
  // Returns the source of `require(name)`.
  using ModuleLoader =
      std::function<StatusOr<std::string>(std::string_view name)>;

  struct Options {
    // Receives what scripts print. Must outlive the VM.
    Logger* logger = nullptr;
    // Without it, `require` finds nothing.
    ModuleLoader load_module;
    size_t memory_limit = size_t{256} << 20;  // Bytes.
    // For each call from C++, in Lua's instructions. This is about half a
    // second on a computer from 2020.
    uint64_t instruction_limit = 50'000'000;
    // Also for each call. This only stops scripts that spend their time in
    // slow functions of the library, because it is not the same in each run.
    std::chrono::milliseconds time_limit = std::chrono::seconds(10);
    uint64_t seed = 0;
  };

  // `functions` must outlive the VM, and not change.
  ScriptVm(const FunctionRegistry& functions, Options options);
  ~ScriptVm();
  ScriptVm(const ScriptVm&) = delete;
  ScriptVm& operator=(const ScriptVm&) = delete;

  // Runs a file, and returns what it returns. `name` is for messages, such as
  // "scripts/player.lua".
  //
  // The message of an error has the place where it happened, and in further
  // lines how the script got there. The code is kResourceExhausted if a limit
  // was reached.
  StatusOr<ScriptValue> Run(std::string_view source, std::string_view name);

  // The same, but only compiles the file. Calling the function runs it.
  StatusOr<ScriptFunction> Load(std::string_view source, std::string_view name);

  // Calls a function that came from this VM. Errors are as for Run.
  StatusOr<ScriptValue> Call(const ScriptFunction& function,
                             std::span<const ScriptValue> arguments);
  StatusOr<ScriptValue> Call(
      const ScriptFunction& function,
      std::initializer_list<ScriptValue> arguments = {}) {
    return Call(function, std::span(arguments.begin(), arguments.size()));
  }

  // Makes `require` load modules again. Functions that already have one keep
  // it.
  void ForgetModules();

  size_t memory_used() const;  // Bytes.

 private:
  class Impl;
  const std::unique_ptr<Impl> impl_;
};

}  // namespace moengine

#endif  // MOENGINE_SCRIPT_SCRIPT_VM_H_
