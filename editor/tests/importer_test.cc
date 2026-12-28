#include "moengine/editor/importer.h"

#include <gtest/gtest.h>

namespace moengine {
namespace {

TEST(ResolveRelativePathTest, FollowsThePath) {
  EXPECT_EQ(*ResolveRelativePath("assets/a/b.gltf", "c.bin"), "assets/a/c.bin");
  EXPECT_EQ(*ResolveRelativePath("assets/a/b.gltf", "./t//c.png"),
            "assets/a/t/c.png");
  EXPECT_EQ(*ResolveRelativePath("assets/a/b.gltf", "../t/c.png"),
            "assets/t/c.png");
  EXPECT_EQ(*ResolveRelativePath("b.gltf", "a/../c"), "c");
}

TEST(ResolveRelativePathTest, StaysInsideTheProject) {
  EXPECT_EQ(ResolveRelativePath("assets/b", "../../c").status().code(),
            StatusCode::kPermissionDenied);
  EXPECT_EQ(ResolveRelativePath("b", "a/../../c").status().code(),
            StatusCode::kPermissionDenied);
  EXPECT_EQ(ResolveRelativePath("assets/b", "/etc/passwd").status().code(),
            StatusCode::kInvalidArgument);
  EXPECT_EQ(ResolveRelativePath("assets/b", "C:\\x").status().code(),
            StatusCode::kInvalidArgument);
}

}  // namespace
}  // namespace moengine
