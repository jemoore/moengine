// Functions that scripts want to have called later.

#ifndef MOENGINE_SCRIPT_SRC_SCRIPT_TIMERS_H_
#define MOENGINE_SCRIPT_SRC_SCRIPT_TIMERS_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include "moengine/script/script_value.h"

namespace moengine {

struct ScriptInstance;

struct ScriptTimer {
  // The instance that made the timer, which ends with it. Without a value,
  // nothing does.
  std::optional<std::weak_ptr<ScriptInstance>> owner;
  ScriptFunction function;
  double due = 0;
  std::optional<double> interval;  // For timers that repeat.
};

class ScriptTimers {
 public:
  // `interval` or, without it, `delay` in seconds.
  int64_t Add(ScriptTimer timer, double delay);
  void Cancel(int64_t id) { timers_.erase(id); }
  void Clear() { timers_.clear(); }

  // Calls `run` for each timer that is due, in the order in which they are, at
  // most once each. It returns false to end the timer, and may add and cancel
  // timers.
  void Advance(double delta,
               const std::function<bool(const ScriptTimer&)>& run);

 private:
  double now_ = 0;
  int64_t last_id_ = 0;
  std::map<int64_t, ScriptTimer> timers_;
};

}  // namespace moengine

#endif  // MOENGINE_SCRIPT_SRC_SCRIPT_TIMERS_H_
