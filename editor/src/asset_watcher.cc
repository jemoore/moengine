#include "moengine/editor/asset_watcher.h"

#include <utility>

namespace moengine {

template <typename Function>
void AssetWatcher::Start(State state, Function function) {
  state_ = state;
  job_done_ = false;
  job_ = jobs_.Submit([this, function = std::move(function)] {
    function();
    job_done_ = true;
  });
}

std::optional<StatusOr<RefreshReport>> AssetWatcher::Update(
    Clock::time_point now) {
  // Without workers, nobody else would run the job.
  if (state_ != State::kIdle && jobs_.worker_count() == 0) jobs_.Wait(job_);

  if (state_ == State::kIdle) {
    if (next_scan_ && now < *next_scan_) return std::nullopt;
    next_scan_ = now + kInterval;
    Start(State::kScanning, [this, outside_files = pipeline_.OutsideFiles()] {
      scan_ = Scan(outside_files);
    });
    return std::nullopt;
  }
  if (!job_done_) return std::nullopt;
  if (state_ == State::kImporting) {
    state_ = State::kIdle;
    return FinishImport();
  }
  state_ = State::kIdle;
  if (!scan_.ok()) return Fail(scan_.status());
  FinishScan();
  return std::nullopt;
}

StatusOr<AssetWatcher::Snapshot> AssetWatcher::Scan(
    const std::vector<std::string>& outside_files) const {
  Snapshot snapshot;
  MO_ASSIGN_OR_RETURN(const bool exists, files_.Exists("assets"));
  if (exists) {
    MO_ASSIGN_OR_RETURN(snapshot, files_.StampFiles("assets"));
  }
  for (const std::string& path : outside_files) {
    const StatusOr<FileStamp> stamp = files_.Stamp(path);
    if (stamp.ok()) snapshot[path] = *stamp;
  }
  return snapshot;
}

void AssetWatcher::FinishScan() {
  Snapshot snapshot = *std::move(scan_);
  const bool is_stable = last_scan_ == snapshot;
  last_scan_ = std::move(snapshot);
  if (!is_stable || imported_ == last_scan_) return;
  // If a file changes from here on, the next scan differs from this one.
  imported_ = last_scan_;
  Start(State::kImporting, [this] { prepared_ = pipeline_.PrepareRefresh(); });
}

std::optional<StatusOr<RefreshReport>> AssetWatcher::FinishImport() {
  if (!prepared_.ok()) return Fail(prepared_.status());
  error_ = OkStatus();
  RefreshReport report = pipeline_.ApplyRefresh(*std::move(prepared_));
  if (report.changed.empty() && report.problems == problems_) {
    return std::nullopt;
  }
  problems_ = report.problems;
  return report;
}

std::optional<StatusOr<RefreshReport>> AssetWatcher::Fail(
    const Status& status) {
  imported_.reset();  // Try again.
  if (status == error_) return std::nullopt;
  error_ = status;
  return status;
}

}  // namespace moengine
