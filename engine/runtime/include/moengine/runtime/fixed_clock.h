// Divides real time into steps of equal length.

#ifndef MOENGINE_RUNTIME_FIXED_CLOCK_H_
#define MOENGINE_RUNTIME_FIXED_CLOCK_H_

#include <chrono>
#include <cstdint>

namespace moengine {

using Duration = std::chrono::nanoseconds;

inline constexpr int kFixedStepsPerSecond = 60;
inline constexpr float kFixedDelta = 1.0f / kFixedStepsPerSecond;  // Seconds.

// If a frame took longer than this many steps, the rest is dropped. Otherwise
// the next frame would have more to do, take even longer, and so on.
inline constexpr int kMaxStepsPerTick = 5;

class FixedClock {
 public:
  struct Advance {
    int steps = 0;            // How many to run now, up to kMaxStepsPerTick.
    Duration dropped{};       // Time that is lost, because there were too many.
    float interpolation = 0;  // How far the time is into the next step, 0 to 1.
  };

  // `scale` is how fast the game goes compared to real time, from 0. More steps
  // are allowed for a fast game. A negative duration counts as zero.
  Advance Add(Duration real, double scale = 1);
  // The same for exactly one step of real time.
  Advance AddStep(double scale = 1);

 private:
  Advance AddUnits(int64_t units, double scale);
  // Time not yet used for a step, in 1/60 nanoseconds. This makes a step a
  // whole number, so that nothing is lost to rounding however long a game runs.
  int64_t remainder_ = 0;
};

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_FIXED_CLOCK_H_
