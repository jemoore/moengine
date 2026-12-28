// Structured logging. There is no global logger; pass one to what needs it.

#ifndef MOENGINE_CORE_LOG_H_
#define MOENGINE_CORE_LOG_H_

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/status.h"

namespace moengine {

enum class LogLevel { kDebug, kInfo, kWarning, kError };

// "debug", "info", "warning" or "error".
std::string_view LogLevelName(LogLevel level);

struct LogField {
  std::string key;
  std::string value;
};

struct LogEntry {
  std::chrono::system_clock::time_point time;
  LogLevel level = LogLevel::kInfo;
  std::string category;  // The module or topic, e.g. "renderer".
  std::string message;
  std::vector<LogField> fields;
};

// One line for people: "<time> <level> [<category>] <message> key=value".
std::string FormatLogText(const LogEntry& entry);

// One JSON object on a single line. Invalid UTF-8 is replaced, not dropped.
std::string FormatLogJson(const LogEntry& entry);

// Receives log entries. Logger never calls a sink from two threads at once.
class LogSink {
 public:
  virtual ~LogSink() = default;
  virtual void Write(const LogEntry& entry) = 0;
  virtual void Flush() {}
};

// Thread-safe. Sinks must not log to the same logger from Write.
class Logger {
 public:
  explicit Logger(LogLevel min_level = LogLevel::kInfo)
      : min_level_(min_level) {}
  Logger(const Logger&) = delete;
  Logger& operator=(const Logger&) = delete;

  void AddSink(std::shared_ptr<LogSink> sink);

  // Entries below the minimum level are discarded. Errors are flushed at once.
  void Log(LogLevel level, std::string_view category, std::string_view message,
           std::initializer_list<LogField> fields = {});

  void Debug(std::string_view category, std::string_view message,
             std::initializer_list<LogField> fields = {}) {
    Log(LogLevel::kDebug, category, message, fields);
  }
  void Info(std::string_view category, std::string_view message,
            std::initializer_list<LogField> fields = {}) {
    Log(LogLevel::kInfo, category, message, fields);
  }
  void Warning(std::string_view category, std::string_view message,
               std::initializer_list<LogField> fields = {}) {
    Log(LogLevel::kWarning, category, message, fields);
  }
  void Error(std::string_view category, std::string_view message,
             std::initializer_list<LogField> fields = {}) {
    Log(LogLevel::kError, category, message, fields);
  }

  void Flush();

 private:
  const LogLevel min_level_;
  std::mutex mutex_;
  std::vector<std::shared_ptr<LogSink>> sinks_;  // Guarded by mutex_.
};

// Writes text to stderr. stdout is reserved for program output and MCP.
class ConsoleLogSink : public LogSink {
 public:
  void Write(const LogEntry& entry) override;
  void Flush() override;
};

// Keeps the most recent entries in memory. Safe to read from any thread.
class MemoryLogSink : public LogSink {
 public:
  explicit MemoryLogSink(size_t capacity);

  void Write(const LogEntry& entry) override;
  // Oldest first.
  std::vector<LogEntry> Entries() const;

 private:
  const size_t capacity_;
  mutable std::mutex mutex_;
  std::deque<LogEntry> entries_;  // Guarded by mutex_.
};

// Writes JSON lines to a file. When the file would exceed `max_bytes`, it is
// renamed to "<name>.1", older files move up, and the oldest is deleted.
class FileLogSink : public LogSink {
 public:
  struct Options {
    uintmax_t max_bytes = uintmax_t{10} * 1024 * 1024;
    int max_old_files = 3;
  };

  // Creates missing parent directories and appends to an existing file.
  static StatusOr<std::shared_ptr<FileLogSink>> Open(
      const std::filesystem::path& path, const Options& options);

  void Write(const LogEntry& entry) override;
  void Flush() override;

 private:
  FileLogSink(std::filesystem::path path, const Options& options,
              std::ofstream stream, uintmax_t size);

  void Rotate();

  const std::filesystem::path path_;
  const Options options_;
  std::ofstream stream_;
  uintmax_t size_;
};

}  // namespace moengine

#endif  // MOENGINE_CORE_LOG_H_
