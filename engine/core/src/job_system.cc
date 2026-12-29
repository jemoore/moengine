#include "moengine/core/job_system.h"

#include <algorithm>
#include <utility>

#include "moengine/core/check.h"

namespace moengine {

JobSystem::JobSystem(int worker_count) {
  MO_CHECK(worker_count >= 0, "worker count must not be negative");
  workers_.reserve(static_cast<size_t>(worker_count));
  for (int i = 0; i < worker_count; ++i) {
    workers_.emplace_back([this] { WorkerLoop(); });
  }
}

// Joining or locking fails only on a bug, and then terminating is right.
// NOLINTNEXTLINE(bugprone-exception-escape)
JobSystem::~JobSystem() {
  {
    const std::scoped_lock lock(mutex_);
    stopping_ = true;
  }
  changed_.notify_all();
  for (std::thread& worker : workers_) worker.join();
  // Only without workers can jobs be left. They may queue further jobs.
  std::unique_lock lock(mutex_);
  while (!queue_.empty()) RunOne(lock);
}

int JobSystem::DefaultWorkerCount() {
  // hardware_concurrency returns 0 if unknown.
  return std::max(1, static_cast<int>(std::thread::hardware_concurrency()) - 1);
}

JobSystem::Handle JobSystem::Submit(std::function<void()> function) {
  MO_CHECK(function != nullptr, "a job needs a function");
  auto job = std::make_shared<Job>();
  job->function = std::move(function);
  {
    const std::scoped_lock lock(mutex_);
    queue_.push_back(job);
  }
  // Workers and waiting threads share the condition variable, so waking only
  // one could pick a thread that is not able to take the job.
  changed_.notify_all();
  return Handle(std::move(job));
}

void JobSystem::Wait(const Handle& handle) {
  MO_CHECK(handle.job_ != nullptr, "cannot wait for an empty job handle");
  std::unique_lock lock(mutex_);
  while (!handle.job_->done) {
    if (!queue_.empty()) {
      RunOne(lock);
    } else {
      changed_.wait(lock);
    }
  }
}

bool JobSystem::IsDone(const Handle& handle) const {
  MO_CHECK(handle.job_ != nullptr, "an empty job handle is never done");
  const std::scoped_lock lock(mutex_);
  return handle.job_->done;
}

void JobSystem::ParallelFor(
    size_t count, size_t grain,
    const std::function<void(size_t, size_t)>& function) {
  MO_CHECK(grain > 0, "grain must be positive");
  std::vector<Handle> handles;
  for (size_t begin = 0; begin < count;) {
    const size_t end = begin + std::min(grain, count - begin);
    handles.push_back(
        Submit([&function, begin, end] { function(begin, end); }));
    begin = end;
  }
  for (const Handle& handle : handles) Wait(handle);
}

void JobSystem::WorkerLoop() {
  std::unique_lock lock(mutex_);
  while (true) {
    changed_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
    if (queue_.empty()) return;  // Stopping, and nothing left to do.
    RunOne(lock);
  }
}

void JobSystem::RunOne(std::unique_lock<std::mutex>& lock) {
  const std::shared_ptr<Job> job = std::move(queue_.front());
  queue_.pop_front();
  lock.unlock();
  job->function();
  // Destroy captured state before reporting completion, because the waiting
  // thread may tear down what it refers to.
  job->function = nullptr;
  lock.lock();
  job->done = true;
  changed_.notify_all();
}

}  // namespace moengine
