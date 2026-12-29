#include "moengine/assets/asset_cache.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace moengine {
namespace {

// The parameter is the number of workers, or -1 to work without jobs.
class AssetCacheTest : public testing::TestWithParam<int> {
 protected:
  void SetUp() override {
    if (GetParam() >= 0) jobs_ = std::make_unique<JobSystem>(GetParam());
    cache_ = std::make_unique<AssetCache<std::string>>(
        jobs_.get(), [this](const AssetId& id) -> StatusOr<std::string> {
          const std::scoped_lock lock(mutex_);
          ++loads_[id];
          if (id == missing_) return Status(StatusCode::kNotFound, "gone");
          return content_;
        });
  }

  int loads(const AssetId& id) {
    const std::scoped_lock lock(mutex_);
    return loads_[id];
  }
  void SetContent(const char* content) {
    const std::scoped_lock lock(mutex_);
    content_ = content;
  }

  const AssetId id_ = AssetId::Random();
  const AssetId missing_ = AssetId::Random();
  std::mutex mutex_;
  std::string content_ = "one";   // Guarded by mutex_.
  std::map<AssetId, int> loads_;  // Guarded by mutex_.
  std::unique_ptr<JobSystem> jobs_;
  std::unique_ptr<AssetCache<std::string>> cache_;
};

TEST_P(AssetCacheTest, SharesWhatIsInUse) {
  AssetHandle<std::string> a = cache_->Load(id_);
  const AssetHandle<std::string> b = cache_->Load(id_);
  cache_->Wait(a);
  EXPECT_EQ(a.state(), AssetState::kReady);
  ASSERT_NE(a.get(), nullptr);
  EXPECT_EQ(*a.get(), "one");
  EXPECT_EQ(a.status(), OkStatus());
  EXPECT_EQ(a.get(), b.get());
  a = {};
  EXPECT_EQ(cache_->Load(id_).get(), b.get());
  EXPECT_EQ(loads(id_), 1);
}

TEST_P(AssetCacheTest, LoadsAgainWhatNobodyUsed) {
  cache_->Wait(cache_->Load(id_));
  const AssetHandle<std::string> again = cache_->Load(id_);
  cache_->Wait(again);
  EXPECT_EQ(loads(id_), 2);
}

TEST_P(AssetCacheTest, ReportsErrors) {
  const AssetHandle<std::string> handle = cache_->Load(missing_);
  cache_->Wait(handle);
  EXPECT_EQ(handle.state(), AssetState::kFailed);
  EXPECT_EQ(handle.get(), nullptr);
  EXPECT_EQ(handle.status(), Status(StatusCode::kNotFound, "gone"));
}

TEST_P(AssetCacheTest, ForgettingKeepsWhatIsInUse) {
  const AssetHandle<std::string> before = cache_->Load(id_);
  cache_->Wait(before);
  SetContent("two");
  EXPECT_EQ(cache_->Load(id_).get(), before.get());
  cache_->Forget(id_);
  const AssetHandle<std::string> after = cache_->Load(id_);
  cache_->Wait(after);
  EXPECT_EQ(*before.get(), "one");
  EXPECT_EQ(*after.get(), "two");
}

TEST_P(AssetCacheTest, HandlesOutliveTheCache) {
  const AssetHandle<std::string> handle = cache_->Load(id_);
  cache_ = nullptr;
  jobs_ = nullptr;
  ASSERT_NE(handle.get(), nullptr);
  EXPECT_EQ(*handle.get(), "one");
}

TEST_P(AssetCacheTest, HoldsManyAssets) {
  std::vector<AssetHandle<std::string>> handles;
  handles.reserve(500);
  for (int i = 0; i < 500; ++i) {
    // Every other one is dropped at once.
    static_cast<void>(cache_->Load(AssetId::Random()));
    handles.push_back(cache_->Load(AssetId::Random()));
  }
  for (const auto& handle : handles) {
    cache_->Wait(handle);
    ASSERT_NE(handle.get(), nullptr);
  }
}

TEST_P(AssetCacheTest, KnowsWhatIsInUseAmongMany) {
  const AssetHandle<std::string> handle = cache_->Load(id_);
  cache_->Wait(handle);
  for (int i = 0; i < 500; ++i) {
    static_cast<void>(cache_->Load(AssetId::Random()));
  }
  EXPECT_EQ(cache_->Load(id_).get(), handle.get());
}

INSTANTIATE_TEST_SUITE_P(WorkerCounts, AssetCacheTest,
                         testing::Values(-1, 0, 1, 4));

TEST(AssetCacheJobsTest, DoesNotStartWhatNobodyWants) {
  int loads = 0;
  JobSystem jobs(0);
  {
    AssetCache<int> cache(&jobs, [&](const AssetId&) { return ++loads; });
    const AssetHandle<int> handle = cache.Load(AssetId::Random());
    EXPECT_EQ(handle.state(), AssetState::kLoading);
    EXPECT_EQ(handle.get(), nullptr);
    EXPECT_EQ(handle.status(), OkStatus());
  }
  EXPECT_EQ(loads, 0);
}

TEST(AssetCacheJobsTest, WaitsForRunningLoadsAtTheEnd) {
  JobSystem jobs(1);
  std::atomic<bool> has_started = false;
  std::atomic<bool> has_finished = false;
  {
    AssetCache<int> cache(&jobs, [&](const AssetId&) {
      has_started = true;
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      has_finished = true;
      return 1;
    });
    AssetHandle<int> handle = cache.Load(AssetId::Random());
    while (!has_started) std::this_thread::yield();
    handle = {};
  }
  EXPECT_TRUE(has_finished);
}

// Mostly for the tsan preset: the state says when the value can be read.
TEST(AssetCacheJobsTest, CanBePolled) {
  JobSystem jobs(2);
  AssetCache<std::string> cache(
      &jobs, [](const AssetId& id) { return id.ToString(); });
  for (int i = 0; i < 100; ++i) {
    const AssetId id = AssetId::Random();
    const AssetHandle<std::string> handle = cache.Load(id);
    while (handle.state() == AssetState::kLoading) std::this_thread::yield();
    ASSERT_EQ(*handle.get(), id.ToString());
  }
}

TEST(AssetHandleDeathTest, EmptyHasNoState) {
  const AssetHandle<int> handle;
  EXPECT_TRUE(handle.is_empty());
  EXPECT_DEATH(static_cast<void>(handle.state()), "empty");
}

}  // namespace
}  // namespace moengine
