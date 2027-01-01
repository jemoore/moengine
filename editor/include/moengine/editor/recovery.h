// Copies of scenes with changes that were not saved, for when the editor ends
// without being asked to.
//
// Each editor writes a file of its own. If two have the same project open, each
// also sees the copies of the other one.

#ifndef MOENGINE_EDITOR_RECOVERY_H_
#define MOENGINE_EDITOR_RECOVERY_H_

#include <chrono>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/file_system.h"
#include "moengine/core/status.h"
#include "moengine/core/uuid.h"

namespace moengine {

struct RecoveryCopy {
  Uuid id;
  std::string scene;  // Its path. Empty if it had none yet.
  std::chrono::sys_seconds time;
  // The hash of the scene file that the changes were made to. Empty if there
  // was none.
  std::string base;
  std::string text;  // See WriteScene.
};

// Replaces the one with the same ID.
Status WriteRecoveryCopy(const FileSystem& files, const RecoveryCopy& copy);
// kNotFound if there is none with this ID.
StatusOr<RecoveryCopy> ReadRecoveryCopy(const FileSystem& files,
                                        const Uuid& id);
Status RemoveRecoveryCopy(const FileSystem& files, const Uuid& id);
// The latest first. Leaves out files that cannot be read.
StatusOr<std::vector<RecoveryCopy>> ListRecoveryCopies(const FileSystem& files);

// Such as "2027-01-31T12:00:00Z".
std::string FormatRecoveryTime(std::chrono::sys_seconds time);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_RECOVERY_H_
