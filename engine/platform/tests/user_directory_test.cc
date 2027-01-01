#include "moengine/platform/user_directory.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>

#include "moengine/core/uuid.h"

namespace moengine {
namespace {

TEST(UserDirectoryTest, IsCreatedInTheUsualPlace) {
  const std::string name = "moengine-test-" + Uuid::Random().ToString();
  const auto directory = UserDirectory(name);
  ASSERT_EQ(directory.status(), OkStatus());
  EXPECT_TRUE(directory->is_absolute());
  EXPECT_TRUE(std::filesystem::is_directory(*directory));
  EXPECT_EQ(directory->filename(), name);
#ifdef _WIN32
  EXPECT_EQ(directory->parent_path().filename(), "Roaming");
#elif defined(__APPLE__)
  EXPECT_EQ(directory->parent_path().filename(), "Application Support");
#endif
  // The second time, it exists already.
  const auto again = UserDirectory(name);
  ASSERT_EQ(again.status(), OkStatus());
  EXPECT_EQ(*again, *directory);
  EXPECT_TRUE(std::filesystem::remove(*directory));
}

}  // namespace
}  // namespace moengine
