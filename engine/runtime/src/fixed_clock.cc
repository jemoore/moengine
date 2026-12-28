#include "moengine/runtime/fixed_clock.h"

#include <algorithm>

namespace moengine {

FixedClock::Advance FixedClock::Add(Duration real) {
  constexpr int64_t kStep = Duration(std::chrono::seconds(1)).count();
  // Far more than is ever used. Prevents an overflow below.
  constexpr Duration kLongest = std::chrono::hours(1);
  remainder_ +=
      std::clamp(real, Duration(0), kLongest).count() * kFixedStepsPerSecond;

  const int64_t due = remainder_ / kStep;
  remainder_ %= kStep;
  const int64_t steps = std::min<int64_t>(due, kMaxStepsPerTick);
  return {.steps = static_cast<int>(steps),
          .dropped = Duration((due - steps) * kStep / kFixedStepsPerSecond),
          .interpolation =
              static_cast<float>(remainder_) / static_cast<float>(kStep)};
}

}  // namespace moengine
