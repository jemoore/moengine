#include "signing.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>

#include "moengine/core/file_system.h"
#include "moengine/core/uuid.h"
#include "moengine/platform/program.h"

namespace moengine {
namespace {

// A text in a script for PowerShell, where nothing but quotes has a meaning.
// Each of these has to be there twice.
std::string PowerShellText(std::string_view text) {
  constexpr std::string_view kQuotes[] = {"'", "\xE2\x80\x98", "\xE2\x80\x99",
                                          "\xE2\x80\x9A", "\xE2\x80\x9B"};
  std::string quoted = "'";
  while (!text.empty()) {
    const auto* const quote =
        std::ranges::find_if(kQuotes, [&](std::string_view candidate) {
          return text.starts_with(candidate);
        });
    const std::string_view part =
        quote == std::end(kQuotes) ? text.substr(0, 1) : *quote;
    quoted += part;
    if (quote != std::end(kQuotes)) quoted += part;
    text.remove_prefix(part.size());
  }
  return quoted + "'";
}

}  // namespace

Status RunSystemTool(const std::string& program,
                     const std::vector<std::string>& arguments) {
  // Apple usually needs a few minutes to check an app.
  constexpr std::chrono::minutes kTimeLimit{30};
  std::error_code error;
  const std::filesystem::path directory =
      std::filesystem::temp_directory_path(error);
  if (error) {
    return Status(StatusCode::kUnavailable,
                  "there is no directory for temporary files");
  }
  const std::filesystem::path path =
      directory / ("moengine-" + Uuid::Random().ToString() + ".txt");
  const StatusOr<int> code = RunProgram(program, arguments, kTimeLimit, path);
  std::string output;
  {
    std::ifstream stream(path, std::ios::binary);
    output.assign(std::istreambuf_iterator<char>(stream), {});
  }
  std::filesystem::remove(path, error);
  if (!code.ok()) return code.status();
  if (*code == 0) return OkStatus();
  constexpr size_t kMaxOutput = 4000;
  output.resize(std::min(output.size(), kMaxOutput));
  return Status(StatusCode::kFailedPrecondition,
                std::format("{} failed: {}", program, output));
}

Status SignMacApp(const std::filesystem::path& app,
                  const std::string& certificate, const RunTool& run) {
  // From the inside to the outside, because the app's signature includes the
  // others.
  for (const std::filesystem::path& path :
       {app / "Contents" / "Frameworks" / "libMoltenVK.dylib", app}) {
    const std::string target = Utf8FromPath(path);
    // Apple only accepts apps with the options and the time.
    const std::vector<std::string> arguments =
        certificate.empty()
            ? std::vector<std::string>{"--force", "--sign", "-", target}
            : std::vector<std::string>{"--force",   "--sign",  certificate,
                                       "--options", "runtime", "--timestamp",
                                       target};
    MO_RETURN_IF_ERROR(run("/usr/bin/codesign", arguments));
  }
  return OkStatus();
}

Status NotarizeMacApp(const std::filesystem::path& app,
                      const std::filesystem::path& archive,
                      const std::string& profile, const RunTool& run) {
  MO_RETURN_IF_ERROR(
      run("/usr/bin/xcrun", {"notarytool", "submit", Utf8FromPath(archive),
                             "--keychain-profile", profile, "--wait"}));
  // Fails if Apple did not accept it.
  return run("/usr/bin/xcrun", {"stapler", "staple", Utf8FromPath(app)});
}

Status SignWindowsProgram(const std::filesystem::path& program,
                          const std::string& thumbprint, const RunTool& run) {
  const bool is_valid =
      thumbprint.size() == 40 && std::ranges::all_of(thumbprint, [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
               (c >= 'A' && c <= 'F');
      });
  if (!is_valid) {
    return Status(StatusCode::kInvalidArgument,
                  "the certificate must be given by its thumbprint, which has "
                  "40 hexadecimal digits");
  }
  // PowerShell is a part of Windows, unlike signtool.
  const std::string script = std::format(
      "$ErrorActionPreference = 'Stop'; "
      "$certificate = Get-ChildItem Cert:\\CurrentUser\\My, "
      "Cert:\\LocalMachine\\My | Where-Object {{ $_.Thumbprint -eq {} }} | "
      "Select-Object -First 1; "
      "if (-not $certificate) {{ Write-Output 'there is no such certificate'; "
      "exit 1 }}; "
      "$result = Set-AuthenticodeSignature -LiteralPath {} "
      "-Certificate $certificate -HashAlgorithm SHA256 "
      "-TimestampServer 'http://timestamp.digicert.com'; "
      "if ($result.Status -ne 'Valid') {{ Write-Output $result.StatusMessage; "
      "exit 1 }}",
      PowerShellText(thumbprint), PowerShellText(Utf8FromPath(program)));
  return run("WindowsPowerShell/v1.0/powershell",
             {"-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass",
              "-Command", script});
}

}  // namespace moengine
