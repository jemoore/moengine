// One file that holds all files of an exported game.

#ifndef MOENGINE_ASSETS_PACKAGE_H_
#define MOENGINE_ASSETS_PACKAGE_H_

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/assets/content_hash.h"
#include "moengine/core/status.h"

namespace moengine {

// Of one file in a package, before compression.
inline constexpr uint64_t kMaxPackedFileBytes = uint64_t{1} << 30;

// Where a package keeps a file, and how.
struct PackedFile {
  enum class Compression : uint8_t { kNone = 0, kZstd = 1 };

  uint64_t offset = 0;
  uint64_t stored_size = 0;
  uint64_t size = 0;
  Compression compression = Compression::kNone;
  ContentHash hash;  // Of the stored bytes.
};

// The content of a file as a package stores it.
struct PackedContent {
  std::string stored;
  uint64_t size = 0;
  PackedFile::Compression compression = PackedFile::Compression::kNone;
  ContentHash hash;
};
// Compresses a file, which takes the longest when writing a package. May be
// called from any thread.
StatusOr<PackedContent> PackContent(std::string_view content);

// Writes a package. The same files in the same order give the same bytes, on
// every platform.
class PackageWriter {
 public:
  // Replaces the file at `path`. It is not a valid package before Finish.
  static StatusOr<std::unique_ptr<PackageWriter>> Create(
      const std::filesystem::path& path);
  PackageWriter(const PackageWriter&) = delete;
  PackageWriter& operator=(const PackageWriter&) = delete;

  // `name` is a virtual path as NormalizeVirtualPath returns it. Fails if the
  // package already has this file.
  Status Add(const std::string& name, const PackedContent& content);
  Status Add(const std::string& name, std::string_view content);

  // Call this once, at the end.
  Status Finish();

 private:
  explicit PackageWriter(std::ofstream stream) : stream_(std::move(stream)) {}

  std::ofstream stream_;
  uint64_t offset_ = 0;
  std::map<std::string, PackedFile> files_;
};

// Reads a package, which may be damaged or malicious. Notices damage, but is no
// protection against someone who changes the package on purpose.
class Package {
 public:
  // Checks the list of files, but not yet the files. kDataLoss if the package
  // is damaged.
  static StatusOr<std::unique_ptr<Package>> Open(
      const std::filesystem::path& path);
  Package(const Package&) = delete;
  Package& operator=(const Package&) = delete;

  // kNotFound if there is no such file, and kDataLoss if it is damaged. May be
  // called from any thread.
  StatusOr<std::string> Read(std::string_view name) const;

  // By name.
  const std::map<std::string, PackedFile, std::less<>>& files() const {
    return files_;
  }

 private:
  explicit Package(std::ifstream stream) : stream_(std::move(stream)) {}

  mutable std::mutex mutex_;
  mutable std::ifstream stream_;  // Guarded by mutex_.
  std::map<std::string, PackedFile, std::less<>> files_;
};

}  // namespace moengine

#endif  // MOENGINE_ASSETS_PACKAGE_H_
