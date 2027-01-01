// Signs exported games, so that systems do not warn of them.

#ifndef MOENGINE_EDITOR_SRC_SIGNING_H_
#define MOENGINE_EDITOR_SRC_SIGNING_H_

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "moengine/core/status.h"

namespace moengine {

// Runs a program of the system, and fails with what it printed if it fails.
using RunTool = std::function<Status(
    const std::string& program, const std::vector<std::string>& arguments)>;
Status RunSystemTool(const std::string& program,
                     const std::vector<std::string>& arguments);

// Signs an app for macOS, which needs a Mac. `certificate` is the name of one
// in the keychain, such as "Developer ID Application: Name (TEAM)". If it is
// empty, the app only gets a checksum, without which Macs do not start it.
Status SignMacApp(const std::filesystem::path& app,
                  const std::string& certificate, const RunTool& run);

// Lets Apple check `archive`, which contains `app`, and adds the result to the
// app. This takes some minutes. `profile` is the name under which the user has
// stored the credentials with "xcrun notarytool store-credentials".
Status NotarizeMacApp(const std::filesystem::path& app,
                      const std::filesystem::path& archive,
                      const std::string& profile, const RunTool& run);

// Signs a program for Windows, which needs Windows. `thumbprint` is that of a
// certificate that the user has installed: 40 hexadecimal digits.
Status SignWindowsProgram(const std::filesystem::path& program,
                          const std::string& thumbprint, const RunTool& run);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_SIGNING_H_
