#include "moengine/core/job_system.h"

#include <gtest/gtest.h>

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

namespace moengine {
namespace {

class JobSystemTest : public testing::TestWithParam<int> {};

INSTANTIATE_TEST_SUITE_P(WorkerCounts, JobSystemTest, testing::Values(0, 1, 4));

TEST_P(JobSystemTest, WaitReturnsAfterJobHasRun) {
  JobSystem jobs(GetParam());
  EXPECT_EQ(jobs.worker_count(), GetParam());
  int value = 0;
  const JobSystem::Handle handle = jobs.Submit([&value] { value = 42; });
  jobs.Wait(handle);
  EXPECT_EQ(value, 42);
  jobs.Wait(handle);  // Waiting again is harmless.
}

TEST_P(JobSystemTest, DestructorFinishesAllJobs) {
  std::atomic<int> count = 0;
  {
    JobSystem jobs(GetParam());
    for (int i = 0; i < 100; ++i) {
      jobs.Submit([&jobs, &count] {
        ++count;
        jobs.Submit([&count] { ++count; });
      });
    }
  }
  EXPECT_EQ(count, 200);
}

TEST_P(JobSystemTest, ParallelForVisitsEachIndexOnce) {
  JobSystem jobs(GetParam());
  for (const size_t count : {0u, 1u, 7u, 64u, 1000u}) {
    std::vector<std::atomic<int>> visits(count);
    std::atomic<bool> grain_respected = true;
    jobs.ParallelFor(count, 7, [&](size_t begin, size_t end) {
      if (begin >= end || end - begin > 7) grain_respected = false;
      for (size_t i = begin; i < end; ++i) ++visits[i];
    });
    EXPECT_TRUE(grain_respected);
    for (const std::atomic<int>& visit : visits) EXPECT_EQ(visit, 1);
  }
}

TEST_P(JobSystemTest, JobsCanWaitForJobs) {
  JobSystem jobs(GetParam());
  std::atomic<int> sum = 0;
  jobs.ParallelFor(8, 1, [&](size_t, size_t) {
    jobs.ParallelFor(8, 1, [&](size_t, size_t) {
      jobs.ParallelFor(8, 1, [&](size_t, size_t) { ++sum; });
    });
  });
  EXPECT_EQ(sum, 512);
}

TEST_P(JobSystemTest, ReleasesCapturedStateBeforeWaitReturns) {
  JobSystem jobs(GetParam());
  const auto state = std::make_shared<int>(1);
  jobs.Wait(jobs.Submit([state] {}));
  EXPECT_EQ(state.use_count(), 1);
}

TEST(JobSystemThreadTest, AcceptsJobsFromManyThreads) {
  JobSystem jobs(2);
  std::atomic<int> count = 0;
  std::vector<std::thread> threads;
  threads.reserve(4);
  for (int i = 0; i < 4; ++i) {
    threads.emplace_back([&] {
      for (int k = 0; k < 200; ++k) jobs.Wait(jobs.Submit([&] { ++count; }));
    });
  }
  for (std::thread& thread : threads) thread.join();
  EXPECT_EQ(count, 800);
}

TEST(JobSystemThreadTest, KnowsWhichJobsAreDone) {
  JobSystem jobs(0);
  const JobSystem::Handle first = jobs.Submit([] {});
  const JobSystem::Handle second = jobs.Submit([] {});
  EXPECT_FALSE(jobs.IsDone(first));
  jobs.Wait(first);
  EXPECT_TRUE(jobs.IsDone(first));
  EXPECT_FALSE(jobs.IsDone(second));
}

TEST(JobSystemThreadTest, WithoutWorkersJobsRunInOrder) {
  JobSystem jobs(0);
  std::vector<int> order;
  jobs.Submit([&] { order.push_back(1); });
  jobs.Submit([&] { order.push_back(2); });
  jobs.Wait(jobs.Submit([&] { order.push_back(3); }));
  EXPECT_EQ(order, (std::vector<int>{1, 2, 3}));
}

TEST(JobSystemThreadTest, DefaultWorkerCountIsPositive) {
  EXPECT_GE(JobSystem::DefaultWorkerCount(), 1);
}

TEST(JobSystemDeathTest, RejectsMisuse) {
  JobSystem jobs(0);
  EXPECT_DEATH(jobs.Wait({}), "empty job handle");
  EXPECT_DEATH(jobs.Submit(nullptr), "needs a function");
  EXPECT_DEATH(jobs.ParallelFor(1, 0, [](size_t, size_t) {}), "grain");
}

}  // namespace
}  // namespace moengine
