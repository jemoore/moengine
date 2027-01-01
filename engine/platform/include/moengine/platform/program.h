// Runs programs that come with the operating system.

#ifndef MOENGINE_PLATFORM_PROGRAM_H_
#define MOENGINE_PLATFORM_PROGRAM_H_

#include <chrono>
#include <filesystem>
#include <span>
#include <string>

#include "moengine/core/status.h"

namespace moengine {

// Runs a program without a shell or a window, waits until it ends, and returns
// its exit code. It gets no input. What it prints goes to the file `output`,
// which is replaced, or is lost if that is empty.
//
// `program` is an absolute path, or only a name. Names are looked up as the
// system does, but on Windows only among the programs of Windows itself, and
// never in the current directory. Everything is UTF-8.
//
// Fails with kNotFound if there is no such program, and with kResourceExhausted
// if the program was stopped because it ran longer than `time_limit`.
StatusOr<int> RunProgram(const std::string& program,
                         std::span<const std::string> arguments,
                         std::chrono::milliseconds time_limit,
                         const std::filesystem::path& output = {});

}  // namespace moengine

#endif  // MOENGINE_PLATFORM_PROGRAM_H_
