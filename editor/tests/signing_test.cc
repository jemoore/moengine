#include "signing.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <format>
#include <string>
#include <vector>

#include "moengine/core/file_system.h"
#include "moengine/core/status.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

class SigningTest : public testing::Test {
 protected:
  // Writes down what would be run.
  const RunTool run_ = [this](const std::string& program,
                              const std::vector<std::string>& arguments) {
    std::string line = program;
    for (const std::string& argument : arguments) line += " " + argument;
    calls_.push_back(line);
    return result_;
  };
  std::vector<std::string> calls_;
  Status result_;
};

TEST_F(SigningTest, SignsAppsFromTheInside) {
  EXPECT_EQ(SignMacApp("/a/G.app", "", run_), OkStatus());
  EXPECT_THAT(calls_,
              ElementsAre("/usr/bin/codesign --force --sign - "
                          "/a/G.app/Contents/Frameworks/libMoltenVK.dylib",
                          "/usr/bin/codesign --force --sign - /a/G.app"));
  calls_.clear();
  EXPECT_EQ(SignMacApp("/a/G.app", "Me (1)", run_), OkStatus());
  ASSERT_THAT(calls_, SizeIs(2));
  EXPECT_EQ(calls_[1],
            "/usr/bin/codesign --force --sign Me (1) --options runtime "
            "--timestamp /a/G.app");
}

TEST_F(SigningTest, AddsTheResultOfTheCheckToTheApp) {
  EXPECT_EQ(NotarizeMacApp("/a/G.app", "/a/g.zip", "me", run_), OkStatus());
  EXPECT_THAT(calls_, ElementsAre("/usr/bin/xcrun notarytool submit /a/g.zip "
                                  "--keychain-profile me --wait",
                                  "/usr/bin/xcrun stapler staple /a/G.app"));
}

TEST_F(SigningTest, StopsAtTheFirstError) {
  result_ = Status(StatusCode::kFailedPrecondition, "no identity found");
  EXPECT_EQ(SignMacApp("/a/G.app", "x", run_), result_);
  EXPECT_EQ(NotarizeMacApp("/a/G.app", "/a/g.zip", "me", run_), result_);
  EXPECT_THAT(calls_, SizeIs(2));
}

TEST_F(SigningTest, SignsProgramsForWindows) {
  const std::string thumbprint(40, 'A');
  EXPECT_EQ(SignWindowsProgram("/a/It's; exit.exe", thumbprint, run_),
            OkStatus());
  ASSERT_THAT(calls_, SizeIs(1));
  EXPECT_THAT(calls_[0], HasSubstr("-eq '" + thumbprint + "'"));
  EXPECT_THAT(calls_[0], HasSubstr("-LiteralPath '/a/It''s; exit.exe' "));
}

// PowerShell also takes these for quotes: U+2018 to U+201B.
TEST_F(SigningTest, EscapesTypographicQuotes) {
  for (const std::string quote :
       {"\xE2\x80\x98", "\xE2\x80\x99", "\xE2\x80\x9A", "\xE2\x80\x9B"}) {
    calls_.clear();
    EXPECT_EQ(
        SignWindowsProgram(PathFromUtf8(std::format("/a/It{}s.exe", quote)),
                           std::string(40, 'A'), run_),
        OkStatus());
    EXPECT_THAT(calls_[0],
                HasSubstr(std::format("'/a/It{0}{0}s.exe' ", quote)));
  }
}

// It becomes a part of a script.
TEST_F(SigningTest, ChecksThumbprints) {
  for (const std::string& wrong :
       {std::string(), std::string(39, 'A'), std::string(41, 'A'),
        std::string(39, 'A') + "'", std::string(39, 'A') + "G"}) {
    EXPECT_EQ(SignWindowsProgram("/a.exe", wrong, run_).code(),
              StatusCode::kInvalidArgument);
  }
  EXPECT_THAT(calls_, IsEmpty());
}

TEST(RunSystemToolTest, TellsWhatAFailedToolHasPrinted) {
  EXPECT_EQ(RunSystemTool(MOENGINE_CMAKE, {"-E", "true"}), OkStatus());
  const Status status =
      RunSystemTool(MOENGINE_CMAKE, {"-E", "cat", "no-such-file"});
  EXPECT_EQ(status.code(), StatusCode::kFailedPrecondition);
  EXPECT_THAT(status.message(), HasSubstr("no-such-file"));
  EXPECT_EQ(RunSystemTool("moengine-no-such-program", {}).code(),
            StatusCode::kNotFound);
}

}  // namespace
}  // namespace moengine
