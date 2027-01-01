#include "moengine/platform/crash_reporter.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "moengine/core/file_system.h"
#include "moengine/core/status.h"
#include "moengine/platform/program.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::HasSubstr;
using testing::Not;
using testing::SizeIs;

class CrashReporterTest : public testing::Test {
 protected:
  void SetUp() override {
    const auto reporter = CrashReporter::Create(Logs(), "test");
    if (reporter.status().code() == StatusCode::kUnimplemented) {
      GTEST_SKIP() << reporter.status();
    }
  }
  std::filesystem::path Logs() const {
    return directory_.path() / "a b" / "logs";
  }

  // Crashes another program, and returns its report.
  std::string Report(const std::string& how) {
    const StatusOr<int> result =
        RunProgram(MOENGINE_CRASH_PROGRAM,
                   std::vector<std::string>{how, Utf8FromPath(Logs())},
                   std::chrono::seconds(60));
    // What the program returns if it does not crash.
    if (result.ok()) {
      EXPECT_NE(*result, 0);
      EXPECT_FALSE(*result > 100 && *result < 105) << *result;
    }
    EXPECT_NE(result.status().code(), StatusCode::kResourceExhausted);
    std::vector<std::filesystem::path> files;
    for (const auto& file : std::filesystem::directory_iterator(Logs())) {
      files.push_back(file.path());
    }
    EXPECT_THAT(files, SizeIs(1));
    if (files.empty()) return "";
    std::ifstream stream(files[0], std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), {}};
  }

  const TempDir directory_;
};

// How many lines the part after "Stack:" has.
ptrdiff_t Frames(const std::string& report) {
  const size_t begin = report.find("Stack:\n");
  const size_t end = report.find("\nLog:");
  if (begin == std::string::npos || end == std::string::npos) return 0;
  return std::count(report.begin() + static_cast<ptrdiff_t>(begin),
                    report.begin() + static_cast<ptrdiff_t>(end), '\n') -
         1;
}

TEST_F(CrashReporterTest, TellsWhatHappened) {
  const std::string report = Report("memory");
  EXPECT_THAT(report, testing::StartsWith("crash program 1.2\n"));
  EXPECT_THAT(report, HasSubstr("at 0x10\n"));
  EXPECT_THAT(report, HasSubstr("crash_program"));  // On the stack.
  EXPECT_GE(Frames(report), 3);
  // The last entries, beginning with a whole one.
  EXPECT_THAT(report, HasSubstr("Log:\n20"));
  EXPECT_THAT(report, HasSubstr("entry 1999\n"));
  EXPECT_THAT(report, Not(HasSubstr("entry 0\n")));
}

TEST_F(CrashReporterTest, ReportsAFullStack) {
  EXPECT_GE(Frames(Report("stack")), 30);
}

TEST_F(CrashReporterTest, KeepsTheTextOfFailedChecks) {
  const std::string report = Report("check");
  EXPECT_THAT(report, HasSubstr("check failed: zero == 1: zero is not one"));
  EXPECT_GE(Frames(report), 3);
}

TEST_F(CrashReporterTest, KeepsTheTextOfExceptions) {
  EXPECT_THAT(Report("exception"), HasSubstr("\nwhat it says\n"));
}

TEST_F(CrashReporterTest, ReportsAbort) {
  EXPECT_GE(Frames(Report("abort")), 3);
}

TEST_F(CrashReporterTest, ReportsOtherThreads) {
  EXPECT_THAT(Report("thread"), HasSubstr("at 0x10\n"));
}

TEST_F(CrashReporterTest, ReportsOneOfSeveralCrashes) {
  const std::string report = Report("threads");
  EXPECT_THAT(report, HasSubstr("entry 1999\n"));
}

TEST_F(CrashReporterTest, WritesNothingWithoutACrash) {
  EXPECT_EQ(*RunProgram(MOENGINE_CRASH_PROGRAM,
                        std::vector<std::string>{"none", Utf8FromPath(Logs())},
                        std::chrono::seconds(60)),
            0);
  EXPECT_FALSE(std::filesystem::exists(Logs()));
}

TEST_F(CrashReporterTest, ThereIsOnlyOne) {
  auto first = CrashReporter::Create(Logs(), "first");
  ASSERT_EQ(first.status(), OkStatus());
  EXPECT_EQ(CrashReporter::Create(Logs(), "second").status().code(),
            StatusCode::kAlreadyExists);
  first->reset();
  EXPECT_EQ(CrashReporter::Create(Logs(), "second").status(), OkStatus());
}

TEST_F(CrashReporterTest, TheDirectoryCanChange) {
  const auto reporter = CrashReporter::Create(Logs(), "test");
  ASSERT_EQ(reporter.status(), OkStatus());
  EXPECT_EQ((*reporter)->path().parent_path(), Logs());
  (*reporter)->SetDirectory(directory_.path());
  EXPECT_EQ((*reporter)->path().parent_path(), directory_.path());
  for (const std::string& none : {std::string(5000, 'a'), std::string()}) {
    (*reporter)->SetDirectory(none);
    EXPECT_TRUE((*reporter)->path().empty());
  }
}

}  // namespace
}  // namespace moengine
