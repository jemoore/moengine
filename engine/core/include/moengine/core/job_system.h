// A fixed pool of worker threads.

#ifndef MOENGINE_CORE_JOB_SYSTEM_H_
#define MOENGINE_CORE_JOB_SYSTEM_H_

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace moengine {

// Jobs must not throw. All methods are thread-safe and may be called from
// inside a job.
class JobSystem {
 private:
  struct Job {
    std::function<void()> function;
    bool done = false;  // Guarded by JobSystem::mutex_.
  };

 public:
  // Identifies a submitted job. Copyable; may outlive the JobSystem.
  class Handle {
   public:
    Handle() = default;

   private:
    friend class JobSystem;
    explicit Handle(std::shared_ptr<Job> job) : job_(std::move(job)) {}
    std::shared_ptr<Job> job_;
  };

  // With zero workers, jobs run inside Wait and the destructor. This makes
  // execution order deterministic for tests.
  explicit JobSystem(int worker_count);
  // Finishes every submitted job first.
  ~JobSystem();
  JobSystem(const JobSystem&) = delete;
  JobSystem& operator=(const JobSystem&) = delete;

  // One worker per hardware thread, less one for the main thread. At least 1.
  static int DefaultWorkerCount();

  Handle Submit(std::function<void()> function);

  // Returns once the job is done. Meanwhile the calling thread runs queued
  // jobs, possibly unrelated ones, so do not hold locks that jobs need.
  void Wait(const Handle& handle);

  // Whether the job has run. Returns immediately.
  bool IsDone(const Handle& handle) const;

  // Splits [0, count) into ranges of at most `grain` items, calls
  // `function(begin, end)` for each, and returns when all are finished.
  void ParallelFor(size_t count, size_t grain,
                   const std::function<void(size_t, size_t)>& function);

  int worker_count() const { return static_cast<int>(workers_.size()); }

 private:
  void WorkerLoop();
  // Runs the oldest queued job with `lock` released, then reacquires it.
  void RunOne(std::unique_lock<std::mutex>& lock);

  mutable std::mutex mutex_;
  std::condition_variable changed_;  // A job was queued or finished, or stop.
  std::deque<std::shared_ptr<Job>> queue_;  // Guarded by mutex_.
  bool stopping_ = false;                   // Guarded by mutex_.
  std::vector<std::thread> workers_;
};

}  // namespace moengine

#endif  // MOENGINE_CORE_JOB_SYSTEM_H_
