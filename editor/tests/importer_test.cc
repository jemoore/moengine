#include "moengine/editor/importer.h"

#include <gtest/gtest.h>

namespace moengine {
namespace {

TEST(ImportedAssetIdTest, NeverChanges) {
  const AssetId source =
      *AssetId::Parse("6f1c0f0e-5f0a-4b43-9d3b-0b9a3f2d7c11");
  EXPECT_EQ(ImportedAssetId(source, ""), source);
  EXPECT_EQ(ImportedAssetId(source, "mesh/Crate").ToString(),
            "13a777c5-dd81-8fb6-b410-ce1979012165");
}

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
