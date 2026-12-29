// Lets Jolt do its work in our JobSystem.

#ifndef MOENGINE_PHYSICS_SRC_JOLT_JOBS_H_
#define MOENGINE_PHYSICS_SRC_JOLT_JOBS_H_

#include "jolt.h"
//
#include <Jolt/Core/JobSystemWithBarrier.h>

#include <condition_variable>
#include <mutex>

#include "moengine/core/job_system.h"

namespace moengine {

// Sets up what Jolt shares between all worlds. Must be called before anything
// else of it is used. Thread-safe.
void InitializeJolt();

class JoltJobs final : public JPH::JobSystemWithBarrier {
 public:
  // `jobs` must have at least one worker, and outlive this.
  explicit JoltJobs(moengine::JobSystem& jobs);
  ~JoltJobs() override;

  int GetMaxConcurrency() const override;
  JobHandle CreateJob(const char* name, JPH::ColorArg color,
                      const JobFunction& function,
                      JPH::uint32 dependencies) override;
  void CreateJobs(const char* name, JPH::ColorArg color,
                  const JobFunction& function, JobHandle* handles,
                  JPH::uint32 count, JPH::uint32 dependencies) override;

 private:
  void QueueJob(Job* job) override;
  void QueueJobs(Job** jobs, JPH::uint count) override;
  void FreeJob(Job* job) override;

  // JPH::JobSystem would be found otherwise.
  moengine::JobSystem& jobs_;
  std::mutex mutex_;
  std::condition_variable idle_;
  int submitted_ = 0;  // Not yet finished. Guarded by mutex_.
};

}  // namespace moengine

#endif  // MOENGINE_PHYSICS_SRC_JOLT_JOBS_H_
