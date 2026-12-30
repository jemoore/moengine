#include "moengine/editor/log_history.h"

namespace moengine {

void LogHistory::Write(const LogEntry& entry) {
  const std::scoped_lock lock(mutex_);
  entries_.push_back({.number = ++last_number_, .entry = entry});
  if (entries_.size() > capacity_) entries_.pop_front();
}

LogHistory::Page LogHistory::Read(const Filter& filter, size_t limit) const {
  const std::scoped_lock lock(mutex_);
  Page page;
  for (const Numbered& numbered : entries_) {
    if (numbered.number <= filter.after ||
        numbered.entry.level < filter.min_level ||
        (!filter.category.empty() &&
         numbered.entry.category != filter.category)) {
      continue;
    }
    if (page.entries.size() == limit) {
      page.has_more = true;
      break;
    }
    page.entries.push_back(numbered);
  }
  return page;
}

uint32_t LogHistory::last_number() const {
  const std::scoped_lock lock(mutex_);
  return last_number_;
}

}  // namespace moengine
