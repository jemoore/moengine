#include "jolt_jobs.h"

#include <Jolt/Core/Factory.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/RegisterTypes.h>

#include <format>

#include "moengine/core/check.h"

namespace moengine {
namespace {

#ifdef JPH_ENABLE_ASSERTS
bool OnAssertFailed(const char* expression, const char* message,
                    const char* file, JPH::uint line) {
  MO_CHECK(false, std::format("Jolt: {} {} ({}:{})", expression,
                              message ? message : "", file, line));
  return true;
}
#endif

}  // namespace

void InitializeJolt() {
  // Jolt keeps these in global variables. They are never freed, because worlds
  // may exist until the end of the program.
  static const bool done = [] {
    JPH::RegisterDefaultAllocator();
#ifdef JPH_ENABLE_ASSERTS
    JPH::AssertFailed = OnAssertFailed;
#endif
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();
    return true;
  }();
  static_cast<void>(done);
}

JoltJobs::JoltJobs(moengine::JobSystem& jobs)
    : JobSystemWithBarrier(JPH::cMaxPhysicsBarriers), jobs_(jobs) {
  MO_CHECK(jobs.worker_count() > 0, "there are no workers");
}

JoltJobs::~JoltJobs() {
  // The world may have run a job itself before a worker got to it. The worker
  // still looks at it later.
  std::unique_lock lock(mutex_);
  idle_.wait(lock, [&] { return submitted_ == 0; });
}

int JoltJobs::GetMaxConcurrency() const { return jobs_.worker_count() + 1; }

JPH::JobHandle JoltJobs::CreateJob(const char* name, JPH::ColorArg color,
                                   const JobFunction& function,
                                   JPH::uint32 dependencies) {
  Job* const job = new Job(name, color, this, function, dependencies);
  // Before queueing, because the job might finish at once.
  JobHandle handle(job);
  if (dependencies == 0) QueueJob(job);
  return handle;
}

void JoltJobs::CreateJobs(const char* name, JPH::ColorArg color,
                          const JobFunction& function, JobHandle* handles,
                          JPH::uint32 count, JPH::uint32 dependencies) {
  for (JPH::uint32 i = 0; i < count; ++i) {
    handles[i] = CreateJob(name, color, function, dependencies);
  }
}

void JoltJobs::QueueJob(Job* job) {
  job->AddRef();
  {
    const std::scoped_lock lock(mutex_);
    ++submitted_;
  }
  jobs_.Submit([this, job] {
    job->Execute();  // Does nothing if it has already run.
    job->Release();
    const std::scoped_lock lock(mutex_);
    --submitted_;
    idle_.notify_all();
  });
}

void JoltJobs::QueueJobs(Job** jobs, JPH::uint count) {
  for (JPH::uint i = 0; i < count; ++i) QueueJob(jobs[i]);
}

void JoltJobs::FreeJob(Job* job) { delete job; }

}  // namespace moengine
