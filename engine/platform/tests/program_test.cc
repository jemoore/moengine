#include "moengine/platform/program.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include "moengine/core/status.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using std::chrono::milliseconds;
using std::chrono::seconds;

// CMake is there wherever these tests are, and can do simple things.
StatusOr<int> RunCMake(std::vector<std::string> arguments,
                       milliseconds time_limit = seconds(60)) {
  arguments.insert(arguments.begin(), "-E");
  return RunProgram(MOENGINE_CMAKE, arguments, time_limit);
}

TEST(RunProgramTest, ReturnsTheExitCode) {
  EXPECT_EQ(*RunCMake({"true"}), 0);
  EXPECT_EQ(*RunCMake({"false"}), 1);
}

TEST(RunProgramTest, PassesArgumentsUnchanged) {
  for (const std::string text :
       {"", "a b", "\"", "a\\", "a b\\", "\\\"", "a\\\\\"b", "%PATH%", "$HOME",
        "*", "'", ";", "&", "caf\xc3\xa9"}) {
    // Compares what it gets with itself, and with something else.
    EXPECT_EQ(*RunProgram(MOENGINE_CMAKE,
                          std::vector<std::string>{
                              "-DACTUAL=" + text,
                              "-DLENGTH=" + std::to_string(text.size()), "-P",
                              MOENGINE_ARGUMENT_SCRIPT},
                          seconds(60)),
              0)
        << text;
  }
}

TEST(RunProgramTest, StopsProgramsThatTakeTooLong) {
  const auto begin = std::chrono::steady_clock::now();
  EXPECT_EQ(RunCMake({"sleep", "60"}, milliseconds(50)).status().code(),
            StatusCode::kResourceExhausted);
  EXPECT_LT(std::chrono::steady_clock::now() - begin, seconds(30));
}

TEST(RunProgramTest, KeepsWhatIsPrinted) {
  const TempDir directory;
  const std::filesystem::path output = directory.path() / "output.txt";
  const auto run = [&](std::vector<std::string> arguments) {
    return *RunProgram(MOENGINE_CMAKE, arguments, seconds(60), output);
  };
  EXPECT_EQ(run({"-E", "echo", "a long first text"}), 0);
  EXPECT_EQ(run({"-E", "echo", "hello"}), 0);
  EXPECT_THAT(ReadRaw(output), testing::MatchesRegex("hello\r?\n"));
  // Errors, too.
  EXPECT_NE(run({"-E", "cat", "no-such-file"}), 0);
  EXPECT_THAT(ReadRaw(output), testing::HasSubstr("no-such-file"));
  EXPECT_FALSE(RunProgram(MOENGINE_CMAKE, std::vector<std::string>{},
                          seconds(60), directory.path() / "no" / "file")
                   .ok());
}

TEST(RunProgramTest, FailsWithoutTheProgram) {
  EXPECT_EQ(
      RunProgram("moengine-no-such-program", {}, seconds(10)).status().code(),
      StatusCode::kNotFound);
  const std::filesystem::path missing =
      std::filesystem::temp_directory_path() / "moengine-no-such-program";
  EXPECT_EQ(RunProgram(missing.string(), {}, seconds(10)).status().code(),
            StatusCode::kNotFound);
}

}  // namespace
}  // namespace moengine
