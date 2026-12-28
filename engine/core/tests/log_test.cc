#include "moengine/core/log.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "moengine/core/json.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using ::testing::ElementsAre;
using ::testing::Field;

LogEntry SampleEntry() {
  return LogEntry{.time = std::chrono::system_clock::time_point(
                      std::chrono::milliseconds(1'500)),
                  .level = LogLevel::kWarning,
                  .category = "assets",
                  .message = "missing file",
                  .fields = {{"path", "a.png"}}};
}

class CountingSink : public LogSink {
 public:
  void Write(const LogEntry&) override { ++writes; }
  void Flush() override { ++flushes; }
  int writes = 0;
  int flushes = 0;
};

TEST(LogFormatTest, Text) {
  EXPECT_EQ(FormatLogText(SampleEntry()),
            "1970-01-01T00:00:01.500Z warning [assets] missing file "
            "path=a.png");
}

TEST(LogFormatTest, JsonIsOneLine) {
  LogEntry entry = SampleEntry();
  entry.message = "two\nlines \"quoted\"";
  const std::string text = FormatLogJson(entry);
  EXPECT_EQ(text.find('\n'), std::string::npos);
  const Json json = ParseJson(text).value();
  EXPECT_EQ(json["message"], entry.message);
  EXPECT_EQ(json["level"], "warning");
  EXPECT_EQ(json["time"], "1970-01-01T00:00:01.500Z");
  EXPECT_EQ(json["fields"]["path"], "a.png");
}

TEST(LogFormatTest, JsonSurvivesInvalidUtf8) {
  LogEntry entry = SampleEntry();
  entry.message = "bad \xFF byte";
  EXPECT_EQ(ParseJson(FormatLogJson(entry)).value()["message"],
            "bad \xEF\xBF\xBD byte");
}

TEST(LogFormatTest, LevelNames) {
  EXPECT_EQ(LogLevelName(LogLevel::kDebug), "debug");
  EXPECT_EQ(LogLevelName(LogLevel::kInfo), "info");
  EXPECT_EQ(LogLevelName(LogLevel::kWarning), "warning");
  EXPECT_EQ(LogLevelName(LogLevel::kError), "error");
}

TEST(LoggerTest, FiltersByLevel) {
  Logger logger(LogLevel::kInfo);
  const auto sink = std::make_shared<MemoryLogSink>(10);
  logger.AddSink(sink);
  logger.Debug("core", "hidden");
  logger.Info("core", "one", {{"k", "v"}});
  logger.Warning("core", "two");
  logger.Error("core", "three");
  EXPECT_THAT(sink->Entries(), ElementsAre(Field(&LogEntry::message, "one"),
                                           Field(&LogEntry::message, "two"),
                                           Field(&LogEntry::message, "three")));
  EXPECT_EQ(sink->Entries()[0].fields[0].value, "v");
}

TEST(LoggerTest, FlushesOnErrorAndOnRequest) {
  Logger logger;
  const auto sink = std::make_shared<CountingSink>();
  logger.AddSink(sink);
  logger.Info("core", "x");
  EXPECT_EQ(sink->flushes, 0);
  logger.Error("core", "x");
  EXPECT_EQ(sink->flushes, 1);
  logger.Flush();
  EXPECT_EQ(sink->flushes, 2);
  EXPECT_EQ(sink->writes, 2);
}

TEST(LoggerTest, AcceptsEntriesFromManyThreads) {
  Logger logger;
  const auto sink = std::make_shared<CountingSink>();
  logger.AddSink(sink);
  std::vector<std::thread> threads;
  threads.reserve(4);
  for (int i = 0; i < 4; ++i) {
    threads.emplace_back([&logger] {
      for (int k = 0; k < 250; ++k) logger.Info("core", "x");
    });
  }
  for (std::thread& thread : threads) thread.join();
  EXPECT_EQ(sink->writes, 1000);
}

TEST(ConsoleLogSinkTest, WritesToStderrOnly) {
  testing::internal::CaptureStdout();
  testing::internal::CaptureStderr();
  ConsoleLogSink sink;
  sink.Write(SampleEntry());
  sink.Flush();
  EXPECT_EQ(testing::internal::GetCapturedStderr(),
            FormatLogText(SampleEntry()) + "\n");
  EXPECT_EQ(testing::internal::GetCapturedStdout(), "");
}

TEST(MemoryLogSinkTest, KeepsMostRecentEntries) {
  MemoryLogSink sink(2);
  for (const char* message : {"a", "b", "c"}) {
    LogEntry entry = SampleEntry();
    entry.message = message;
    sink.Write(entry);
  }
  EXPECT_THAT(sink.Entries(), ElementsAre(Field(&LogEntry::message, "b"),
                                          Field(&LogEntry::message, "c")));
}

TEST(FileLogSinkTest, CreatesDirectoriesAndAppends) {
  const TempDir dir;
  const auto path = dir.path() / "logs" / "engine.log";
  for (int i = 0; i < 2; ++i) {
    const auto sink = FileLogSink::Open(path, {});
    ASSERT_TRUE(sink.ok()) << sink.status();
    (*sink)->Write(SampleEntry());
  }
  const std::string line = FormatLogJson(SampleEntry()) + "\n";
  EXPECT_EQ(ReadRaw(path), line + line);
}

TEST(FileLogSinkTest, RotatesAndDeletesOldest) {
  const TempDir dir;
  const auto path = dir.path() / "engine.log";
  const auto line = [](int i) {
    LogEntry entry = SampleEntry();
    entry.message = std::to_string(i);
    return entry;
  };
  const size_t line_size = FormatLogJson(line(0)).size() + 1;
  {
    const auto sink = FileLogSink::Open(
        path, {.max_bytes = line_size * 2, .max_old_files = 2});
    ASSERT_TRUE(sink.ok()) << sink.status();
    for (int i = 0; i < 9; ++i) (*sink)->Write(line(i));
  }
  // Two entries per file. The files with 0 to 3 have been deleted, leaving
  // 4 and 5, 6 and 7, and 8.
  EXPECT_EQ(ReadRaw(path), FormatLogJson(line(8)) + "\n");
  EXPECT_EQ(ReadRaw(dir.path() / "engine.log.1"),
            FormatLogJson(line(6)) + "\n" + FormatLogJson(line(7)) + "\n");
  EXPECT_EQ(ReadRaw(dir.path() / "engine.log.2"),
            FormatLogJson(line(4)) + "\n" + FormatLogJson(line(5)) + "\n");
  EXPECT_FALSE(std::filesystem::exists(dir.path() / "engine.log.3"));
}

TEST(FileLogSinkTest, CanKeepNoOldFiles) {
  const TempDir dir;
  const auto path = dir.path() / "engine.log";
  {
    const auto sink =
        FileLogSink::Open(path, {.max_bytes = 1, .max_old_files = 0});
    ASSERT_TRUE(sink.ok()) << sink.status();
    (*sink)->Write(SampleEntry());
    (*sink)->Write(SampleEntry());
  }
  EXPECT_EQ(ReadRaw(path), FormatLogJson(SampleEntry()) + "\n");
  EXPECT_FALSE(std::filesystem::exists(dir.path() / "engine.log.1"));
}

TEST(FileLogSinkTest, OpenReportsFailure) {
  const TempDir dir;
  WriteRaw(dir.path() / "file", "");
  EXPECT_FALSE(FileLogSink::Open(dir.path() / "file" / "x.log", {}).ok());
  EXPECT_FALSE(FileLogSink::Open(dir.path(), {}).ok());
}

}  // namespace
}  // namespace moengine
