#include "moengine/runtime/fixed_clock.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace moengine {

namespace {

constexpr int64_t kStep = Duration(std::chrono::seconds(1)).count();

}  // namespace

FixedClock::Advance FixedClock::Add(Duration real, double scale) {
  // Far more than is ever used. Prevents an overflow.
  constexpr Duration kLongest = std::chrono::hours(1);
  return AddUnits(
      std::clamp(real, Duration(0), kLongest).count() * kFixedStepsPerSecond,
      scale);
}

FixedClock::Advance FixedClock::AddStep(double scale) {
  return AddUnits(kStep, scale);
}

FixedClock::Advance FixedClock::AddUnits(int64_t units, double scale) {
  // Exact without a scale.
  remainder_ +=
      scale == 1 ? units : std::llround(static_cast<double>(units) * scale);
  const auto max_steps =
      static_cast<int64_t>(std::ceil(kMaxStepsPerTick * std::max(scale, 1.0)));
  const int64_t due = remainder_ / kStep;
  remainder_ %= kStep;
  const int64_t steps = std::min(due, max_steps);
  return {.steps = static_cast<int>(steps),
          .dropped = Duration((due - steps) * kStep / kFixedStepsPerSecond),
          .interpolation =
              static_cast<float>(remainder_) / static_cast<float>(kStep)};
}

}  // namespace moengine
