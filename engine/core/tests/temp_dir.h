#ifndef MOENGINE_CORE_TESTS_TEMP_DIR_H_
#define MOENGINE_CORE_TESTS_TEMP_DIR_H_

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

#include "moengine/core/uuid.h"

namespace moengine {

// A new directory that is deleted with its contents at the end of the test.
class TempDir {
 public:
  TempDir()
      : path_(
            std::filesystem::canonical(std::filesystem::temp_directory_path()) /
            ("moengine-test-" + Uuid::Random().ToString())) {
    std::filesystem::create_directories(path_);
  }
  ~TempDir() {
    std::error_code ignored;
    std::filesystem::remove_all(path_, ignored);
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;

  const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

inline void WriteRaw(const std::filesystem::path& path,
                     std::string_view content) {
  std::ofstream(path, std::ios::binary) << content;
}

inline std::string ReadRaw(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}

}  // namespace moengine

#endif  // MOENGINE_CORE_TESTS_TEMP_DIR_H_
