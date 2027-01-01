#include "moengine/core/file_system.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

#include "temp_dir.h"

namespace moengine {
namespace {

namespace fs = std::filesystem;
using ::testing::ElementsAre;

TEST(FileNameForTest, GivesANameForEveryPlatform) {
  const std::pair<std::string, std::string> cases[] = {
      {"Tetris", "Tetris"},
      {"What? A Game!", "What A Game!"},
      {"a/b\\c:d\n", "abcd"},
      {"Gl\xC3\xBC"
       "ck",
       "Gl\xC3\xBC"
       "ck"},
      {"..hidden. ", "hidden"},
      {"", "Game"},
      {" ... ", "Game"},
      {"???", "Game"},
      {"\xFF", "Game"},
      {"con", "Game con"},
      {"COM1.x", "Game COM1.x"},
      {std::string(300, 'x'), std::string(100, 'x')},
      // The last character would be cut in half.
      {std::string(99, 'x') + "\xC3\xBC", std::string(99, 'x')}};
  for (const auto& [text, name] : cases) {
    EXPECT_EQ(FileNameFor(text), name) << text;
    EXPECT_EQ(NormalizeVirtualPath(name).status(), OkStatus());
  }
}

TEST(NormalizeVirtualPathTest, Normalizes) {
  EXPECT_EQ(NormalizeVirtualPath("").value(), "");
  EXPECT_EQ(NormalizeVirtualPath(".").value(), "");
  EXPECT_EQ(NormalizeVirtualPath("a/b.txt").value(), "a/b.txt");
  EXPECT_EQ(NormalizeVirtualPath("./a//b/./c/").value(), "a/b/c");
  EXPECT_EQ(NormalizeVirtualPath("caf\xC3\xA9/\xF0\x9F\x8E\xAE.png").value(),
            "caf\xC3\xA9/\xF0\x9F\x8E\xAE.png");
  EXPECT_EQ(NormalizeVirtualPath(".hidden/..a/console").value(),
            ".hidden/..a/console");
}

TEST(NormalizeVirtualPathTest, RejectsUnsafeAndUnportablePaths) {
  using std::string_view_literals::operator""sv;
  for (const std::string_view path : {"/etc/passwd"sv,
                                      ".."sv,
                                      "a/../b"sv,
                                      "a/.."sv,
                                      "C:/x"sv,
                                      "C:x"sv,
                                      "a\\b"sv,
                                      "..\\b"sv,
                                      "a\0b"sv,
                                      "a\nb"sv,
                                      "a?"sv,
                                      "a*"sv,
                                      "a."sv,
                                      "a /b"sv,
                                      "NUL"sv,
                                      "nul.txt"sv,
                                      "a/com1"sv,
                                      "LPT9.x"sv,
                                      "\xFF"sv,
                                      "\xC0\xAE\xC0\xAE/x"sv,
                                      "\xED\xA0\x80"sv,
                                      "\xE2\x82"sv,
                                      "\xF4\x90\x80\x80"sv}) {
    EXPECT_EQ(NormalizeVirtualPath(path).status().code(),
              StatusCode::kInvalidArgument)
        << path;
  }
  EXPECT_FALSE(NormalizeVirtualPath(std::string(256, 'a')).ok());
  EXPECT_TRUE(NormalizeVirtualPath(std::string(255, 'a')).ok());
}

class FileSystemTest : public testing::Test {
 protected:
  void SetUp() override {
    fs::create_directories(dir_.path() / "project");
    StatusOr<FileSystem> files = FileSystem::Open(dir_.path() / "project");
    ASSERT_TRUE(files.ok()) << files.status();
    files_.emplace(*std::move(files));
  }

  const FileSystem& files() const { return *files_; }
  fs::path root() const { return dir_.path() / "project"; }
  fs::path outside() const { return dir_.path(); }

  // Windows permits links only with special rights; tests skip without them.
  static bool TryLink(const fs::path& target, const fs::path& link) {
    std::error_code error;
    if (fs::is_directory(target)) {
      fs::create_directory_symlink(target, link, error);
    } else {
      fs::create_symlink(target, link, error);
    }
    return !error;
  }

 private:
  TempDir dir_;
  std::optional<FileSystem> files_;
};

TEST_F(FileSystemTest, OpenRequiresDirectory) {
  EXPECT_EQ(FileSystem::Open(root() / "missing").status().code(),
            StatusCode::kNotFound);
  WriteRaw(root() / "file", "");
  EXPECT_EQ(FileSystem::Open(root() / "file").status().code(),
            StatusCode::kInvalidArgument);
}

TEST_F(FileSystemTest, WritesAndReadsBack) {
  const std::string content("a\0b\r\n\xFF", 6);
  ASSERT_TRUE(files().WriteFile("new/dir/data.bin", content).ok());
  EXPECT_EQ(files().ReadFile("new/dir/data.bin").value(), content);
  EXPECT_EQ(ReadRaw(root() / "new" / "dir" / "data.bin"), content);
}

TEST_F(FileSystemTest, HandlesLargeAndEmptyFiles) {
  std::string large(300'000, 'x');
  large.back() = 'y';
  ASSERT_TRUE(files().WriteFile("large", large).ok());
  EXPECT_EQ(files().ReadFile("large").value(), large);
  ASSERT_TRUE(files().WriteFile("large", "").ok());
  EXPECT_EQ(files().ReadFile("large").value(), "");
}

TEST_F(FileSystemTest, WriteReplacesAndLeavesNoTemporaryFiles) {
  ASSERT_TRUE(files().WriteFile("a.txt", "old").ok());
  ASSERT_TRUE(files().WriteFile("a.txt", "new").ok());
  EXPECT_EQ(files().ReadFile("a.txt").value(), "new");
  EXPECT_THAT(files().ListFiles("").value(), ElementsAre("a.txt"));
}

TEST_F(FileSystemTest, FailedWriteLeavesNoTemporaryFiles) {
  ASSERT_TRUE(files().WriteFile("dir/a.txt", "a").ok());
  EXPECT_FALSE(files().WriteFile("dir", "x").ok());
  EXPECT_FALSE(files().WriteFile("", "x").ok());
  EXPECT_FALSE(files().WriteFile("dir/a.txt/b", "x").ok());
  EXPECT_THAT(files().ListFiles("").value(), ElementsAre("dir/a.txt"));
}

TEST_F(FileSystemTest, HandlesUnicodeNames) {
  const std::string name = "\xE6\x97\xA5\xE6\x9C\xAC.txt";
  ASSERT_TRUE(files().WriteFile(name, "x").ok());
  EXPECT_THAT(files().ListFiles("").value(), ElementsAre(name));
  EXPECT_EQ(files().ReadFile(name).value(), "x");
}

TEST_F(FileSystemTest, ReadReportsProblems) {
  EXPECT_EQ(files().ReadFile("missing").status().code(), StatusCode::kNotFound);
  EXPECT_EQ(files().ReadFile("../secret").status().code(),
            StatusCode::kInvalidArgument);
  EXPECT_EQ(files().ReadFile("").status().code(), StatusCode::kInvalidArgument);
  ASSERT_TRUE(files().WriteFile("five", "12345").ok());
  EXPECT_TRUE(files().ReadFile("five", 5).ok());
  EXPECT_EQ(files().ReadFile("five", 4).status().code(),
            StatusCode::kResourceExhausted);
}

TEST_F(FileSystemTest, ExistsAndRemove) {
  EXPECT_FALSE(files().Exists("a").value());
  ASSERT_TRUE(files().WriteFile("a", "").ok());
  EXPECT_TRUE(files().Exists("a").value());
  EXPECT_FALSE(files().Exists("../a").ok());
  EXPECT_TRUE(files().RemoveFile("a").ok());
  EXPECT_EQ(files().RemoveFile("a").code(), StatusCode::kNotFound);
  fs::create_directories(root() / "dir");
  EXPECT_EQ(files().RemoveFile("dir").code(), StatusCode::kInvalidArgument);
  EXPECT_TRUE(files().Exists("dir").value());
}

TEST_F(FileSystemTest, ListsSortedAndRelativeToRoot) {
  for (const char* path : {"b", "a/z", "a/c/d", "e"}) {
    ASSERT_TRUE(files().WriteFile(path, "").ok());
  }
  EXPECT_THAT(files().ListFiles("").value(),
              ElementsAre("a/c/d", "a/z", "b", "e"));
  EXPECT_THAT(files().ListFiles("a/").value(), ElementsAre("a/c/d", "a/z"));
  EXPECT_FALSE(files().ListFiles("missing").ok());
}

TEST_F(FileSystemTest, StampsShowChanges) {
  ASSERT_EQ(files().WriteFile("a/b.txt", "one"), OkStatus());
  ASSERT_EQ(files().WriteFile("c.txt", ""), OkStatus());
  const auto stamp = files().Stamp("a/b.txt");
  ASSERT_EQ(stamp.status(), OkStatus());
  EXPECT_EQ(stamp->size, 3);
  const auto all = files().StampFiles("");
  ASSERT_EQ(all.status(), OkStatus());
  ASSERT_EQ(all->size(), 2);
  EXPECT_EQ(all->at("a/b.txt"), *stamp);
  EXPECT_EQ(all->at("c.txt").size, 0);

  std::filesystem::last_write_time(root() / "a/b.txt",
                                   stamp->modified + std::chrono::seconds(1));
  EXPECT_NE(*files().Stamp("a/b.txt"), *stamp);
  EXPECT_EQ(files().Stamp("missing").status().code(), StatusCode::kNotFound);
  EXPECT_EQ(files().Stamp("a").status().code(), StatusCode::kInvalidArgument);
  EXPECT_FALSE(files().StampFiles("missing").ok());
}

TEST_F(FileSystemTest, FollowsLinksInsideRoot) {
  ASSERT_TRUE(files().WriteFile("real/a.txt", "a").ok());
  if (!TryLink(root() / "real", root() / "link")) GTEST_SKIP();
  EXPECT_EQ(files().ReadFile("link/a.txt").value(), "a");
  EXPECT_THAT(files().ListFiles("").value(), ElementsAre("real/a.txt"));
}

TEST_F(FileSystemTest, RefusesLinksThatLeaveRoot) {
  WriteRaw(outside() / "secret", "s");
  if (!TryLink(outside(), root() / "dir") ||
      !TryLink(outside() / "secret", root() / "file")) {
    GTEST_SKIP();
  }
  for (const char* path : {"file", "dir/secret", "dir/new"}) {
    EXPECT_EQ(files().ReadFile(path).status().code(),
              StatusCode::kPermissionDenied);
    EXPECT_EQ(files().WriteFile(path, "x").code(),
              StatusCode::kPermissionDenied);
    EXPECT_EQ(files().RemoveFile(path).code(), StatusCode::kPermissionDenied);
  }
  EXPECT_EQ(ReadRaw(outside() / "secret"), "s");
  EXPECT_FALSE(fs::exists(outside() / "new"));
}

TEST_F(FileSystemTest, RefusesBrokenAndCircularLinks) {
  if (!TryLink(outside() / "missing", root() / "broken") ||
      !TryLink(root() / "loop", root() / "loop")) {
    GTEST_SKIP();
  }
  EXPECT_FALSE(files().WriteFile("broken", "x").ok());
  EXPECT_FALSE(files().WriteFile("loop", "x").ok());
  EXPECT_FALSE(fs::exists(outside() / "missing"));
}

TEST_F(FileSystemTest, SimilarSiblingNameIsOutside) {
  fs::create_directories(outside() / "project-private");
  if (!TryLink(outside() / "project-private", root() / "link")) GTEST_SKIP();
  EXPECT_EQ(files().Resolve("link/x").status().code(),
            StatusCode::kPermissionDenied);
}

}  // namespace
}  // namespace moengine
