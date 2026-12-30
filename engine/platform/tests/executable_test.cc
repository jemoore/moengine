#include "moengine/platform/executable.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>

#include "moengine/core/status.h"

namespace moengine {
namespace {

TEST(ExecutableDirectoryTest, HasThisProgram) {
  const StatusOr<std::filesystem::path> directory = ExecutableDirectory();
  ASSERT_EQ(directory.status(), OkStatus());
  EXPECT_TRUE(directory->is_absolute());
  const std::filesystem::directory_iterator files(*directory);
  EXPECT_TRUE(std::any_of(begin(files), end(files),
                          [](const std::filesystem::directory_entry& file) {
                            return file.path().stem() ==
                                   "moengine_platform_tests";
                          }));
}

}  // namespace
}  // namespace moengine
