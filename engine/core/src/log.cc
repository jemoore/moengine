#include "moengine/core/log.h"

#include <cstdio>
#include <format>
#include <system_error>
#include <utility>

#include "moengine/core/check.h"
#include "moengine/core/json.h"

namespace moengine {
namespace {

std::string FormatTime(std::chrono::system_clock::time_point time) {
  return std::format("{:%FT%T}Z",
                     std::chrono::floor<std::chrono::milliseconds>(time));
}

// "game.log" becomes "game.log.2".
std::filesystem::path OldFilePath(const std::filesystem::path& path,
                                  int index) {
  std::filesystem::path result = path;
  result += std::format(".{}", index);
  return result;
}

}  // namespace

std::string_view LogLevelName(LogLevel level) {
  switch (level) {
    case LogLevel::kDebug:
      return "debug";
    case LogLevel::kInfo:
      return "info";
    case LogLevel::kWarning:
      return "warning";
    case LogLevel::kError:
      return "error";
  }
  return "unknown";
}

std::string FormatLogText(const LogEntry& entry) {
  std::string text =
      std::format("{} {:<7} [{}] {}", FormatTime(entry.time),
                  LogLevelName(entry.level), entry.category, entry.message);
  for (const LogField& field : entry.fields) {
    text += std::format(" {}={}", field.key, field.value);
  }
  return text;
}

std::string FormatLogJson(const LogEntry& entry) {
  Json json = {{"time", FormatTime(entry.time)},
               {"level", LogLevelName(entry.level)},
               {"category", entry.category},
               {"message", entry.message}};
  if (!entry.fields.empty()) {
    Json& fields = json["fields"] = Json::object();
    for (const LogField& field : entry.fields) {
      fields[field.key] = field.value;
    }
  }
  // Does not throw: `replace` handles invalid UTF-8 and there are no numbers.
  return json.dump(/*indent=*/-1, /*indent_char=*/' ', /*ensure_ascii=*/false,
                   Json::error_handler_t::replace);
}

void Logger::AddSink(std::shared_ptr<LogSink> sink) {
  MO_CHECK(sink != nullptr, "a log sink must not be null");
  const std::scoped_lock lock(mutex_);
  sinks_.push_back(std::move(sink));
}

void Logger::Log(LogLevel level, std::string_view category,
                 std::string_view message,
                 std::initializer_list<LogField> fields) {
  if (level < min_level_) return;
  LogEntry entry{.time = {},
                 .level = level,
                 .category = std::string(category),
                 .message = std::string(message),
                 .fields = fields};
  const std::scoped_lock lock(mutex_);
  // Taken under the lock so that entries are in time order.
  entry.time = std::chrono::system_clock::now();
  for (const auto& sink : sinks_) {
    sink->Write(entry);
    if (level == LogLevel::kError) sink->Flush();
  }
}

void Logger::Flush() {
  const std::scoped_lock lock(mutex_);
  for (const auto& sink : sinks_) sink->Flush();
}

void ConsoleLogSink::Write(const LogEntry& entry) {
  const std::string line = FormatLogText(entry) + "\n";
  std::fwrite(line.data(), 1, line.size(), stderr);
}

void ConsoleLogSink::Flush() { std::fflush(stderr); }

MemoryLogSink::MemoryLogSink(size_t capacity) : capacity_(capacity) {
  MO_CHECK(capacity > 0, "a memory log needs room for at least one entry");
}

void MemoryLogSink::Write(const LogEntry& entry) {
  const std::scoped_lock lock(mutex_);
  if (entries_.size() == capacity_) entries_.pop_front();
  entries_.push_back(entry);
}

std::vector<LogEntry> MemoryLogSink::Entries() const {
  const std::scoped_lock lock(mutex_);
  return {entries_.begin(), entries_.end()};
}

StatusOr<std::shared_ptr<FileLogSink>> FileLogSink::Open(
    const std::filesystem::path& path, const Options& options) {
  MO_CHECK(options.max_old_files >= 0, "max_old_files must not be negative");
  std::error_code error;
  if (path.has_parent_path()) {
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) {
      return Status(StatusCode::kUnavailable,
                    "cannot create the log directory: " + error.message());
    }
  }
  std::ofstream stream(path, std::ios::binary | std::ios::app);
  if (!stream) {
    return Status(StatusCode::kUnavailable, "cannot open the log file");
  }
  const uintmax_t size = std::filesystem::file_size(path, error);
  return std::shared_ptr<FileLogSink>(
      new FileLogSink(path, options, std::move(stream), error ? 0 : size));
}

FileLogSink::FileLogSink(std::filesystem::path path, const Options& options,
                         std::ofstream stream, uintmax_t size)
    : path_(std::move(path)),
      options_(options),
      stream_(std::move(stream)),
      size_(size) {}

void FileLogSink::Write(const LogEntry& entry) {
  const std::string line = FormatLogJson(entry) + "\n";
  if (size_ > 0 && size_ + line.size() > options_.max_bytes) Rotate();
  // A full disk must not stop the program; the entry is lost and the next
  // write tries again.
  stream_.clear();
  stream_.write(line.data(), static_cast<std::streamsize>(line.size()));
  size_ += line.size();
}

void FileLogSink::Flush() { stream_.flush(); }

void FileLogSink::Rotate() {
  stream_.close();
  // Failures are ignored: at worst, logging continues in the current file.
  std::error_code ignored;
  if (options_.max_old_files == 0) {
    std::filesystem::remove(path_, ignored);
  } else {
    std::filesystem::remove(OldFilePath(path_, options_.max_old_files),
                            ignored);
    for (int i = options_.max_old_files - 1; i >= 1; --i) {
      std::filesystem::rename(OldFilePath(path_, i), OldFilePath(path_, i + 1),
                              ignored);
    }
    std::filesystem::rename(path_, OldFilePath(path_, 1), ignored);
  }
  stream_.open(path_, std::ios::binary | std::ios::app);
  size_ = 0;
}

}  // namespace moengine
