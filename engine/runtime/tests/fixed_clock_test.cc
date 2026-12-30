#include "moengine/runtime/fixed_clock.h"

#include <gtest/gtest.h>

#include <random>

namespace moengine {
namespace {

using std::chrono::milliseconds;
using std::chrono::minutes;
using std::chrono::nanoseconds;
using std::chrono::seconds;

TEST(FixedClockTest, RunsWholeStepsAndKeepsTheRest) {
  FixedClock clock;
  EXPECT_EQ(clock.Add(milliseconds(10)).steps, 0);
  const FixedClock::Advance advance = clock.Add(milliseconds(10));
  EXPECT_EQ(advance.steps, 1);
  EXPECT_EQ(advance.dropped, Duration(0));
  // 20 ms are 1.2 steps.
  EXPECT_NEAR(advance.interpolation, 0.2f, 1e-6f);
}

TEST(FixedClockTest, IsExactOverALongTime) {
  // Frames at 144 Hz, rounded down to nanoseconds, for 10 hours.
  FixedClock clock;
  constexpr int64_t kFrames = int64_t{144} * 3600 * 10;
  constexpr int64_t kFrame = 1'000'000'000 / 144;
  int64_t steps = 0;
  for (int64_t i = 0; i < kFrames; ++i) {
    steps += clock.Add(nanoseconds(kFrame)).steps;
  }
  EXPECT_EQ(steps, kFrames * kFrame * 60 / 1'000'000'000);
}

TEST(FixedClockTest, DoesNotDependOnHowTimeIsDivided) {
  std::mt19937 random(1);
  FixedClock clock;
  Duration total{};
  int64_t steps = 0;
  for (int i = 0; i < 10'000; ++i) {
    const nanoseconds frame(random() % 80'000'000);
    total += frame;
    const FixedClock::Advance advance = clock.Add(frame);
    steps += advance.steps;
    ASSERT_GE(advance.interpolation, 0);
    ASSERT_LE(advance.interpolation, 1);
    ASSERT_EQ(advance.dropped, Duration(0));
  }
  EXPECT_EQ(steps, total.count() * 60 / 1'000'000'000);
}

TEST(FixedClockTest, DropsWhatIsTooMuch) {
  FixedClock clock;
  FixedClock::Advance advance = clock.Add(seconds(1));
  EXPECT_EQ(advance.steps, kMaxStepsPerTick);
  EXPECT_EQ(advance.dropped, Duration(seconds(1)) * 55 / 60);
  // It does not come back later.
  EXPECT_EQ(clock.Add(milliseconds(1)).steps, 0);

  advance = clock.Add(Duration::max());
  EXPECT_EQ(advance.steps, kMaxStepsPerTick);
  EXPECT_GT(advance.dropped, minutes(59));
}

TEST(FixedClockTest, CanGoFasterAndSlower) {
  FixedClock clock;
  EXPECT_EQ(clock.AddStep(0.5).steps, 0);
  const FixedClock::Advance second = clock.AddStep(0.5);
  EXPECT_EQ(second.steps, 1);
  EXPECT_EQ(second.interpolation, 0);
  EXPECT_EQ(clock.AddStep(0).steps, 0);
  EXPECT_EQ(clock.Add(std::chrono::seconds(100), 0).steps, 0);
  EXPECT_EQ(clock.AddStep(10).steps, 10);  // More than kMaxStepsPerTick.
  EXPECT_EQ(clock.Add(std::chrono::milliseconds(50), 2).steps, 6);
  EXPECT_EQ(clock.Add(std::chrono::seconds(1), 2).steps, 2 * kMaxStepsPerTick);
}

TEST(FixedClockTest, IgnoresNegativeTime) {
  FixedClock clock;
  clock.Add(milliseconds(16));
  EXPECT_EQ(clock.Add(milliseconds(-10)).steps, 0);
  EXPECT_EQ(clock.Add(Duration::min()).steps, 0);
  EXPECT_EQ(clock.Add(milliseconds(1)).steps, 1);
}

}  // namespace
}  // namespace moengine
