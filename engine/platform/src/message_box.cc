#include "moengine/platform/message_box.h"

#include <iostream>

#ifdef _WIN32
#include <windows.h>

#include <filesystem>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>

#include <memory>
#else
#include <chrono>
#include <utility>
#include <vector>

#include "moengine/platform/program.h"
#endif

namespace moengine {

void ShowError(const std::string& title, const std::string& text) {
  std::cerr << title << ": " << text << std::endl;  // NOLINT: flushes.
#ifdef _WIN32
  const auto to_wide = [](const std::string& utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()))
        .wstring();
  };
  MessageBoxW(nullptr, to_wide(text).c_str(), to_wide(title).c_str(),
              MB_OK | MB_ICONERROR);
#elif defined(__APPLE__)
  const auto to_cf = [](const std::string& utf8) {
    return std::unique_ptr<const __CFString, decltype(&CFRelease)>(
        CFStringCreateWithCString(nullptr, utf8.c_str(), kCFStringEncodingUTF8),
        &CFRelease);
  };
  const auto cf_title = to_cf(title);
  const auto cf_text = to_cf(text);
  CFUserNotificationDisplayAlert(
      /*timeout=*/0, kCFUserNotificationStopAlertLevel, nullptr, nullptr,
      nullptr, cf_title.get(), cf_text.get(), nullptr, nullptr, nullptr,
      nullptr);
#else
  // Those of GNOME, KDE and X11.
  const std::pair<std::string, std::vector<std::string>> programs[] = {
      {"zenity", {"--error", "--no-markup", "--title", title, "--text", text}},
      {"kdialog", {"--title", title, "--error", text}},
      {"xmessage", {"-center", title + "\n\n" + text}}};
  for (const auto& [program, arguments] : programs) {
    const StatusOr<int> code =
        RunProgram(program, arguments, std::chrono::hours(1));
    // They fail without a display. A dialog that was closed gives 1.
    if (code.ok() && (*code == 0 || *code == 1)) return;
  }
#endif
}

}  // namespace moengine
