// File access confined to one directory, such as a game project.

#ifndef MOENGINE_CORE_FILE_SYSTEM_H_
#define MOENGINE_CORE_FILE_SYSTEM_H_

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/status.h"

namespace moengine {

inline constexpr uintmax_t kDefaultMaxFileBytes = uintmax_t{1} << 30;

// The encoding of paths differs between systems, so never convert them with
// their own functions. The text has '/' as the separator.
std::filesystem::path PathFromUtf8(std::string_view text);
std::string Utf8FromPath(const std::filesystem::path& path);

// Checks and normalizes a virtual path: relative, UTF-8, separated by '/'.
// Removes "." and repeated slashes. Rejects "..", absolute paths, and names
// that some supported platform cannot store, so projects stay portable.
// The root itself is "".
StatusOr<std::string> NormalizeVirtualPath(std::string_view path);

// A name for a file or directory that every platform can store, as similar to
// `text` as possible: "What? A Game!" gives "What A Game!". Never empty.
std::string FileNameFor(std::string_view text);

// Differs, in practice, once a file has other content. A change that keeps the
// size within the resolution of the clock, which can be two seconds, is missed.
struct FileStamp {
  uintmax_t size = 0;
  std::filesystem::file_time_type modified;

  friend bool operator==(const FileStamp&, const FileStamp&) = default;
};

// Gives access to the files below a root directory. Symbolic links are
// followed only if they stay inside the root.
//
// This stops project files and scripts from reaching other files. It does not
// defend against another program changing links while a call is running.
class FileSystem {
 public:
  // `root` must be an existing directory.
  static StatusOr<FileSystem> Open(const std::filesystem::path& root);

  const std::filesystem::path& root() const { return root_; }

  // The real location of `path`, which need not exist.
  StatusOr<std::filesystem::path> Resolve(std::string_view path) const;

  // False if missing. An error if the path is invalid or leaves the root.
  StatusOr<bool> Exists(std::string_view path) const;

  // Fails with kResourceExhausted if the file is larger than `max_bytes`.
  StatusOr<std::string> ReadFile(
      std::string_view path, uintmax_t max_bytes = kDefaultMaxFileBytes) const;

  // Replaces the file in one step, creating parent directories. After a crash
  // or error the old or the new content is present, never a mixture.
  Status WriteFile(std::string_view path, std::string_view content) const;

  // Deletes one file. Refuses directories.
  Status RemoveFile(std::string_view path) const;

  // Virtual paths of all regular files below `directory`, sorted. Symbolic
  // links are skipped.
  StatusOr<std::vector<std::string>> ListFiles(
      std::string_view directory) const;

  // Much cheaper than reading the file.
  StatusOr<FileStamp> Stamp(std::string_view path) const;
  // The same for all files that ListFiles gives.
  StatusOr<std::map<std::string, FileStamp>> StampFiles(
      std::string_view directory) const;

 private:
  // Calls `visit(virtual_path, entry)` for all regular files.
  template <typename Function>
  Status ForEachFile(std::string_view directory, const Function& visit) const;

  explicit FileSystem(std::filesystem::path root) : root_(std::move(root)) {}

  std::filesystem::path root_;  // Canonical.
};

}  // namespace moengine

#endif  // MOENGINE_CORE_FILE_SYSTEM_H_
