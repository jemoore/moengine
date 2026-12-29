#include "script_timers.h"

#include <algorithm>
#include <utility>

namespace moengine {

int64_t ScriptTimers::Add(ScriptTimer timer, double delay) {
  timer.due = now_ + delay;
  timers_.emplace(++last_id_, std::move(timer));
  return last_id_;
}

void ScriptTimers::Advance(double delta,
                           const std::function<bool(const ScriptTimer&)>& run) {
  now_ += delta;
  std::vector<std::pair<double, int64_t>> due;
  for (const auto& [id, timer] : timers_) {
    if (timer.due <= now_) due.emplace_back(timer.due, id);
  }
  std::ranges::sort(due);
  for (const auto& [time, id] : due) {
    const auto it = timers_.find(id);
    if (it == timers_.end()) continue;  // Another one cancelled it.
    // A copy, because the function may cancel its own timer.
    const ScriptTimer timer = it->second;
    if (timer.interval) {
      // Late ones are not made up for, but the rhythm stays.
      it->second.due = std::max(timer.due + *timer.interval, now_);
    } else {
      timers_.erase(it);
    }
    if (!run(timer)) timers_.erase(id);
  }
}

}  // namespace moengine
