// Writes the archives in which games are distributed.

#ifndef MOENGINE_EDITOR_ARCHIVE_H_
#define MOENGINE_EDITOR_ARCHIVE_H_

#include <filesystem>
#include <string>
#include <vector>

#include "moengine/core/status.h"

namespace moengine {

struct ArchivedFile {
  std::filesystem::path source;
  // In the archive, as UTF-8 and separated by '/', such as "Tetris/Tetris".
  std::string name;
  bool is_executable = false;
  // Saves the time to compress it once more.
  bool is_compressed = false;
};

// Both replace the file at `path`. They store no times and no users, so that
// the same files give the same bytes. Permissions are kept, whatever system
// this runs on.
//
// A ZIP file, for Windows and macOS. Fails if it would become larger than 4 GB.
Status WriteZip(const std::filesystem::path& path,
                const std::vector<ArchivedFile>& files);
// A .tar.gz file, for Linux. Each file can have up to 8 GB.
Status WriteTarGz(const std::filesystem::path& path,
                  const std::vector<ArchivedFile>& files);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_ARCHIVE_H_
