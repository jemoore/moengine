// Imports assets again as soon as their files change.

#ifndef MOENGINE_EDITOR_ASSET_WATCHER_H_
#define MOENGINE_EDITOR_ASSET_WATCHER_H_

#include <atomic>
#include <chrono>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "moengine/core/file_system.h"
#include "moengine/core/job_system.h"
#include "moengine/core/status.h"
#include "moengine/editor/asset_pipeline.h"

namespace moengine {

// Looks at the files regularly, instead of asking the operating system for
// notifications. Those work differently everywhere, can get lost, and are
// missing on network drives.
class AssetWatcher {
 public:
  using Clock = std::chrono::steady_clock;

  // How often to look. A changed file is imported once it has stayed the same
  // from one time to the next, so that no half-written file is read.
  static constexpr std::chrono::milliseconds kInterval{500};

  // All must outlive the watcher, which is the only one to refresh the pipeline
  // from now on.
  //
  // Imports can take many seconds, so `jobs` should not be used for anything
  // else: a thread that waits for a job also runs others.
  AssetWatcher(const FileSystem& files, AssetPipeline& pipeline,
               JobSystem& jobs)
      : files_(files), pipeline_(pipeline), jobs_(jobs) {}
  // Waits for a running import.
  ~AssetWatcher() {
    if (state_ != State::kIdle) jobs_.Wait(job_);
  }
  AssetWatcher(const AssetWatcher&) = delete;
  AssetWatcher& operator=(const AssetWatcher&) = delete;

  // Call this once per frame, with the current time. The work happens in jobs,
  // and new assets appear in the pipeline only during this call. Returns a
  // report when assets or problems have changed, and an error, once, when the
  // project cannot be read.
  std::optional<StatusOr<RefreshReport>> Update(Clock::time_point now);

 private:
  using Snapshot = std::map<std::string, FileStamp>;
  enum class State { kIdle, kScanning, kImporting };

  template <typename Function>
  void Start(State state, Function function);
  StatusOr<Snapshot> Scan(const std::vector<std::string>& outside_files) const;
  void FinishScan();
  std::optional<StatusOr<RefreshReport>> FinishImport();
  std::optional<StatusOr<RefreshReport>> Fail(const Status& status);

  const FileSystem& files_;
  AssetPipeline& pipeline_;
  JobSystem& jobs_;

  State state_ = State::kIdle;
  std::optional<Clock::time_point> next_scan_;
  std::optional<Snapshot> last_scan_;
  std::optional<Snapshot> imported_;  // Nothing if an import is needed.
  std::vector<AssetProblem> problems_;
  Status error_;  // The last one returned, or OK if it is over.

  JobSystem::Handle job_;
  // Set by the job after its last access to the two below.
  std::atomic<bool> job_done_ = false;
  StatusOr<Snapshot> scan_ = Snapshot();
  StatusOr<AssetPipeline::Prepared> prepared_ = AssetPipeline::Prepared();
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_ASSET_WATCHER_H_
