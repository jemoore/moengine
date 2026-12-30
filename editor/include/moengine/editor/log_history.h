// Log entries that can be asked for later.

#ifndef MOENGINE_EDITOR_LOG_HISTORY_H_
#define MOENGINE_EDITOR_LOG_HISTORY_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "moengine/core/log.h"

namespace moengine {

// Keeps the most recent entries and numbers them, so that a reader can continue
// where it stopped. Safe to read from any thread.
class LogHistory : public LogSink {
 public:
  struct Numbered {
    uint32_t number = 0;  // From 1, without gaps.
    LogEntry entry;
  };
  struct Filter {
    uint32_t after = 0;  // Only entries with a higher number.
    LogLevel min_level = LogLevel::kDebug;
    std::string category;  // Empty for all.
  };
  struct Page {
    std::vector<Numbered> entries;  // Oldest first.
    bool has_more = false;
  };

  explicit LogHistory(size_t capacity) : capacity_(capacity) {}

  void Write(const LogEntry& entry) override;

  // At most `limit` entries, beginning with the oldest that match.
  Page Read(const Filter& filter, size_t limit) const;
  // Of the newest entry, or 0.
  uint32_t last_number() const;

 private:
  const size_t capacity_;
  mutable std::mutex mutex_;
  std::deque<Numbered> entries_;  // Guarded by mutex_.
  uint32_t last_number_ = 0;      // Guarded by mutex_.
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_LOG_HISTORY_H_
