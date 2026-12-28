#include "moengine/assets/content_hash.h"

#include <gtest/gtest.h>

#include <string>

namespace moengine {
namespace {

TEST(ContentHashTest, NeverChanges) {
  // The first is the published value for empty input.
  EXPECT_EQ(HashContent("").ToString(), "99aa06d3014798d86001c324468d497f");
  EXPECT_EQ(HashContent("moengine").ToString(),
            "bdc27dca950f3f2ba67fe6f738ef1998");
  EXPECT_EQ(
      ContentHasher().Add("moengine").Add(uint64_t{7}).Finish().ToString(),
      "26f4144b4db6d63945fa91aa75f3aec0");
}

TEST(ContentHashTest, DependsOnEveryByte) {
  std::string content(10'000, 'x');
  const ContentHash original = HashContent(content);
  for (const size_t i : {size_t{0}, size_t{5'000}, content.size() - 1}) {
    content[i] = 'y';
    EXPECT_NE(HashContent(content), original) << i;
    content[i] = 'x';
  }
  EXPECT_EQ(HashContent(content), original);
}

TEST(ContentHasherTest, SeparatesValues) {
  const ContentHash hash = ContentHasher().Add("ab").Add("c").Finish();
  EXPECT_EQ(ContentHasher().Add("ab").Add("c").Finish(), hash);
  EXPECT_NE(ContentHasher().Add("a").Add("bc").Finish(), hash);
  EXPECT_NE(ContentHasher().Add("abc").Finish(), hash);
  EXPECT_NE(ContentHasher().Add("ab").Add("c").Add("").Finish(), hash);
  EXPECT_NE(ContentHasher().Add(HashContent("a")).Finish(),
            ContentHasher().Add(HashContent("b")).Finish());
}

TEST(ContentHasherTest, CanContinueAfterFinish) {
  ContentHasher hasher;
  hasher.Add("a");
  EXPECT_EQ(hasher.Finish(), ContentHasher().Add("a").Finish());
  hasher.Add("b");
  EXPECT_EQ(hasher.Finish(), ContentHasher().Add("a").Add("b").Finish());
}

}  // namespace
}  // namespace moengine
