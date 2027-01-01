// Writes a file if this program crashes, which helps to find the reason.
//
// The file has the reason, the addresses on the stack of the thread, and the
// last log entries. It stays on this computer.

#ifndef MOENGINE_PLATFORM_CRASH_REPORTER_H_
#define MOENGINE_PLATFORM_CRASH_REPORTER_H_

#include <filesystem>
#include <memory>
#include <string_view>

#include "moengine/core/log.h"
#include "moengine/core/status.h"

namespace moengine {

// A crash belongs to the whole process, so there can be only one of these at a
// time. Until it is destroyed, it writes the report, and then lets the program
// end as it would without it. Add it to a logger to have the entries in there.
class CrashReporter : public LogSink {
 public:
  // `directory` gets a file "crash-<time of this call>.txt". It is created when
  // it is needed, and so is its parent. Without one, nothing is written.
  // `program` is the name and version for the report.
  //
  // Fails with kAlreadyExists if there is one, and with kUnimplemented if this
  // is a build with a sanitizer, which has better reports.
  static StatusOr<std::shared_ptr<CrashReporter>> Create(
      const std::filesystem::path& directory, std::string_view program);
  ~CrashReporter() override;
  CrashReporter(const CrashReporter&) = delete;
  CrashReporter& operator=(const CrashReporter&) = delete;

  void Write(const LogEntry& entry) override;

  // Where a report would be. This may change at any time.
  std::filesystem::path path() const;
  void SetDirectory(const std::filesystem::path& directory);

  struct Impl;  // Only for the handlers of crashes.

 private:
  explicit CrashReporter(std::unique_ptr<Impl> impl);

  const std::unique_ptr<Impl> impl_;
};

}  // namespace moengine

#endif  // MOENGINE_PLATFORM_CRASH_REPORTER_H_
