// Loads assets in jobs and shares them between their users.

#ifndef MOENGINE_ASSETS_ASSET_CACHE_H_
#define MOENGINE_ASSETS_ASSET_CACHE_H_

#include <atomic>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <unordered_map>
#include <utility>

#include "moengine/core/check.h"
#include "moengine/core/job_system.h"
#include "moengine/core/status.h"
#include "moengine/reflect/references.h"

namespace moengine {

enum class AssetState { kLoading, kReady, kFailed };

template <typename T>
class AssetCache;

// A reference to an asset, which stays in memory as long as there is one.
// Copies refer to the same asset. An asset never changes: when its file does,
// AssetCache::Load returns another one. Thread-safe like a std::shared_ptr.
template <typename T>
class AssetHandle {
 public:
  // Refers to nothing.
  AssetHandle() = default;

  bool is_empty() const { return data_ == nullptr; }

  // The functions below require that this is not empty.

  AssetState state() const {
    MO_CHECK(data_ != nullptr, "the asset handle is empty");
    return data_->state.load(std::memory_order_acquire);
  }
  // Null unless the asset is ready.
  const T* get() const {
    return state() == AssetState::kReady ? &*data_->result : nullptr;
  }
  // Why loading failed. OK if it has not.
  Status status() const {
    return state() == AssetState::kFailed ? data_->result.status() : OkStatus();
  }

 private:
  friend class AssetCache<T>;
  struct Data {
    // Once this is no longer kLoading, `result` does not change.
    std::atomic<AssetState> state = AssetState::kLoading;
    StatusOr<T> result = Status(StatusCode::kUnavailable, "still loading");
    JobSystem::Handle job;  // Only for AssetCache. Empty without jobs.
  };
  explicit AssetHandle(std::shared_ptr<Data> data) : data_(std::move(data)) {}

  std::shared_ptr<Data> data_;
};

// For one type of asset. Not thread-safe itself, unlike the handles.
template <typename T>
class AssetCache {
 public:
  // Reads and decodes an asset. Called from several threads at the same time.
  using Loader = std::function<StatusOr<T>(const AssetId&)>;

  // `jobs` must outlive this. If it is null, Load does all the work itself.
  AssetCache(JobSystem* jobs, Loader load)
      : jobs_(jobs), load_(std::move(load)) {
    MO_CHECK(load_ != nullptr, "the cache needs a loader");
  }
  // Waits for what is being loaded. What no handle refers to is not started.
  ~AssetCache() {
    for (const JobSystem::Handle& job : running_) jobs_->Wait(job);
  }
  AssetCache(const AssetCache&) = delete;
  AssetCache& operator=(const AssetCache&) = delete;

  // Starts loading, unless there is a handle to this asset already. If all
  // handles are dropped before it has started, it is not loaded.
  AssetHandle<T> Load(const AssetId& id) {
    std::weak_ptr<Data>& known = known_[id];
    if (std::shared_ptr<Data> data = known.lock()) {
      return AssetHandle<T>(std::move(data));
    }
    const auto data = std::make_shared<Data>();
    known = data;
    if (jobs_) {
      while (!running_.empty() && jobs_->IsDone(running_.front())) {
        running_.pop_front();
      }
      data->job = jobs_->Submit([this, id, weak = std::weak_ptr(data)] {
        if (const std::shared_ptr<Data> wanted = weak.lock()) {
          Finish(id, *wanted);
        }
      });
      running_.push_back(data->job);
    } else {
      Finish(id, *data);
    }
    RemoveUnused();
    return AssetHandle<T>(data);
  }

  // Returns once `handle` is no longer loading.
  void Wait(const AssetHandle<T>& handle) {
    if (handle.state() == AssetState::kLoading) jobs_->Wait(handle.data_->job);
  }

  // The next Load loads this asset again, because its file has changed. Handles
  // to the previous one stay as they are.
  void Forget(const AssetId& id) { known_.erase(id); }

 private:
  using Data = AssetHandle<T>::Data;

  void Finish(const AssetId& id, Data& data) const {
    data.result = load_(id);
    data.state.store(
        data.result.ok() ? AssetState::kReady : AssetState::kFailed,
        std::memory_order_release);
  }

  // Now and then, so that `known_` cannot grow without end.
  void RemoveUnused() {
    if (known_.size() < cleanup_size_) return;
    std::erase_if(known_,
                  [](const auto& item) { return item.second.expired(); });
    cleanup_size_ = 2 * known_.size() + kMinCleanupSize;
  }

  static constexpr size_t kMinCleanupSize = 64;

  JobSystem* const jobs_;
  const Loader load_;
  std::unordered_map<AssetId, std::weak_ptr<Data>> known_;
  size_t cleanup_size_ = kMinCleanupSize;
  // Oldest first. May contain some that are done.
  std::deque<JobSystem::Handle> running_;
};

}  // namespace moengine

#endif  // MOENGINE_ASSETS_ASSET_CACHE_H_
