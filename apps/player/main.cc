// The program that exported games consist of, beside their package.

#include <charconv>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "moengine/core/file_system.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/platform/crash_reporter.h"
#include "moengine/platform/executable.h"
#include "moengine/platform/message_box.h"
#include "moengine/platform/user_directory.h"
#include "moengine/runtime/game_package.h"
#include "moengine/runtime/player.h"

namespace moengine {
namespace {

// Only for tests; players start games without arguments.
constexpr std::string_view kUsage =
    R"(Usage: [--frames N [--headless]] [--log FILE]
  --frames N   Ends after N frames, and fails if something went wrong. Does not
               touch what the player has saved.
  --headless   Without window and sound.
  --log FILE   Writes messages to this file, as JSON lines.
)";

struct Arguments {
  int frames = 0;
  bool headless = false;
  std::filesystem::path log;
};

StatusOr<Arguments> ParseArguments(const std::vector<std::string>& texts) {
  const auto invalid = [](const std::string& message) {
    return Status(StatusCode::kInvalidArgument, message);
  };
  Arguments arguments;
  for (size_t i = 0; i < texts.size(); ++i) {
    const std::string& text = texts[i];
    if (text == "--headless") {
      arguments.headless = true;
    } else if (text == "--log" && i + 1 < texts.size()) {
      arguments.log = PathFromUtf8(texts[++i]);
    } else if (text == "--frames" && i + 1 < texts.size()) {
      const std::string& number = texts[++i];
      const auto [end, error] = std::from_chars(
          number.data(), number.data() + number.size(), arguments.frames);
      if (error != std::errc() || end != number.data() + number.size() ||
          arguments.frames <= 0) {
        return invalid("--frames needs a positive number");
      }
    } else {
      return invalid("unknown argument \"" + text + "\"");
    }
  }
  if (arguments.headless && arguments.frames == 0) {
    return invalid("--headless needs --frames");
  }
  return arguments;
}

// Where things are below the directory of this program.
#ifdef __APPLE__
constexpr const char* kPackageDirectory = "../Resources";
constexpr const char* kVulkanLibrary = "../Frameworks/libMoltenVK.dylib";
#else
constexpr const char* kPackageDirectory = ".";
constexpr const char* kVulkanLibrary = "";  // The system's.
#endif

// Problems with the log do not keep anyone from playing.
void AddLogFile(Logger& logger, const std::filesystem::path& path) {
  const auto sink = FileLogSink::Open(path, {});
  if (sink.ok()) {
    logger.AddSink(*sink);
  } else {
    logger.Warning("player", sink.status().message());
  }
}

// `title` becomes the name of the game once it is known.
Status Run(const Arguments& arguments, std::string& title) {
  Logger logger;
  logger.AddSink(std::make_shared<ConsoleLogSink>());
  if (!arguments.log.empty()) AddLogFile(logger, arguments.log);
  const auto log_failure = [&](const Status& status) {
    if (!status.ok()) logger.Error("player", status.message());
    return status;
  };

  const StatusOr<std::filesystem::path> directory = ExecutableDirectory();
  if (!directory.ok()) return log_failure(directory.status());
  const StatusOr<std::unique_ptr<GamePackage>> package =
      GamePackage::Open(*directory / kPackageDirectory / kGamePackageName);
  if (!package.ok()) {
    return log_failure(package.status().WithContext(kGamePackageName));
  }
  title = (*package)->settings().name;
  PlayerOptions options{.package = package->get(),
                        .logger = &logger,
                        .user_directory = {},
                        .vulkan_library = {},
                        .frame_limit = arguments.frames};
  if (*kVulkanLibrary != '\0') {
    options.vulkan_library = (*directory / kVulkanLibrary).string();
  }
  if (arguments.headless) return log_failure(TestGame(options));
  if (arguments.frames > 0) return log_failure(PlayGame(options));

  // Without this directory, the game forgets everything at the end.
  const StatusOr<std::filesystem::path> user =
      UserDirectory(FileNameFor(title));
  if (user.ok()) {
    options.user_directory = *user;
    AddLogFile(logger, *user / "logs" / "game.log");
    const StatusOr<std::shared_ptr<CrashReporter>> crashes =
        CrashReporter::Create(
            *user / "logs",
            std::format("{} {}, moengine {}", title,
                        (*package)->settings().version, MOENGINE_VERSION));
    if (crashes.ok()) logger.AddSink(*crashes);
  } else {
    logger.Error("player", user.status().message());
  }
  return log_failure(PlayGame(options));
}

std::string MessageFor(const Status& status) {
  if (status.code() == StatusCode::kUnavailable) {
    return "This game needs a graphics card whose driver supports Vulkan 1.3. "
           "A newer driver may help.\n\n" +
           status.message();
  }
  if (status.code() == StatusCode::kDataLoss ||
      status.code() == StatusCode::kNotFound) {
    return "Files of this game are damaged or missing. Installing it again may "
           "help.\n\n" +
           status.message();
  }
  return "The game has to end because of an error.\n\n" + status.message();
}

int Main(const std::vector<std::string>& texts) {
  const StatusOr<Arguments> arguments = ParseArguments(texts);
  if (!arguments.ok()) {
    std::cerr << arguments.status().message() << "\n" << kUsage;
    return 2;
  }
  std::string title = "Game";
  const Status status = Run(*arguments, title);
  if (status.ok()) return 0;
  // Nobody would close a message in a test.
  if (arguments->frames == 0) ShowError(title, MessageFor(status));
  return 1;
}

}  // namespace
}  // namespace moengine

int main(int argc, char** argv) {
  try {
    return moengine::Main(std::vector<std::string>(argv + 1, argv + argc));
  } catch (const std::exception& error) {
    // Only for lack of memory and the like.
    std::fputs(error.what(), stderr);
    return 1;
  }
}
