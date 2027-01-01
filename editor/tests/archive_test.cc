#include "moengine/editor/archive.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "crc32.h"
#include "moengine/core/file_system.h"
#include "moengine/platform/program.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::HasSubstr;

class ArchiveTest : public testing::Test {
 protected:
  std::filesystem::path File(const std::string& name,
                             const std::string& content) {
    const std::filesystem::path path = directory_.path() / name;
    WriteRaw(path, content);
    return path;
  }

  // Some of everything that can go wrong.
  std::vector<ArchivedFile> SomeFiles() {
    const std::string long_name = "Game/" + std::string(120, 'n') + "/file";
    std::string noise;
    uint32_t state = 1;
    for (int i = 0; i < 100'000; ++i) {
      state = state * 1664525 + 1013904223;
      noise += static_cast<char>(state >> 24);
    }
    contents_ = {{"Game/program", std::string(70'000, 'x')},
                 {"Game/empty", ""},
                 {"Game/\xC3\xBC.txt", "text"},
                 {"Game/noise", noise},
                 {long_name, "deep"}};
    std::vector<ArchivedFile> files;
    files.reserve(contents_.size());
    for (size_t i = 0; i < contents_.size(); ++i) {
      files.push_back({.source = File(std::to_string(i), contents_[i].second),
                       .name = contents_[i].first,
                       .is_executable = i == 0,
                       .is_compressed = i == 3});
    }
    return files;
  }

  // With the tar of the system, which reads both formats except on Linux.
  void ExpectUnpacks(const std::filesystem::path& archive) {
    const std::filesystem::path to = directory_.path() / "unpacked";
    std::filesystem::create_directory(to);
    const std::vector<std::string> arguments = {"-xf", Utf8FromPath(archive),
                                                "-C", Utf8FromPath(to)};
    const auto code = RunProgram("tar", arguments, std::chrono::minutes(1));
    ASSERT_EQ(code.status(), OkStatus());
    ASSERT_EQ(*code, 0);
    for (const auto& [name, content] : contents_) {
      EXPECT_EQ(ReadRaw(to / PathFromUtf8(name)), content) << name;
    }
#ifndef _WIN32
    using std::filesystem::perms;
    const auto is_executable = [&](const char* name) {
      return (std::filesystem::status(to / name).permissions() &
              perms::owner_exec) != perms::none;
    };
    EXPECT_TRUE(is_executable("Game/program"));
    EXPECT_FALSE(is_executable("Game/noise"));
#endif
  }

  const TempDir directory_;
  std::vector<std::pair<std::string, std::string>> contents_;
};

TEST_F(ArchiveTest, OtherProgramsReadTarFiles) {
  const auto path = directory_.path() / "game.tar.gz";
  ASSERT_EQ(WriteTarGz(path, SomeFiles()), OkStatus());
  // Compressed, except for the noise.
  EXPECT_LT(std::filesystem::file_size(path), 103'000);
  ExpectUnpacks(path);
}

TEST_F(ArchiveTest, OtherProgramsReadZipFiles) {
  const auto path = directory_.path() / "game.zip";
  ASSERT_EQ(WriteZip(path, SomeFiles()), OkStatus());
  EXPECT_LT(std::filesystem::file_size(path), 103'000);
#ifndef __linux__
  ExpectUnpacks(path);
#endif
}

// The same on every system, so the test above counts for all.
TEST_F(ArchiveTest, GivesTheSameBytesEverywhere) {
  const std::vector<ArchivedFile> files = SomeFiles();
  const auto tar = directory_.path() / "game.tar.gz";
  const auto zip = directory_.path() / "game.zip";
  ASSERT_EQ(WriteTarGz(tar, files), OkStatus());
  ASSERT_EQ(WriteZip(zip, files), OkStatus());
  EXPECT_EQ(Crc32(ReadRaw(tar)), 2529603742);
  EXPECT_EQ(Crc32(ReadRaw(zip)), 3021300167);
}

TEST_F(ArchiveTest, ReportsFilesThatCannotBeReadOrWritten) {
  const std::vector<ArchivedFile> missing = {
      {.source = directory_.path() / "gone", .name = "Game/gone"}};
  const auto path = directory_.path() / "game.zip";
  EXPECT_THAT(WriteZip(path, missing).message(), HasSubstr("Game/gone"));
  EXPECT_THAT(WriteTarGz(path, missing).message(), HasSubstr("Game/gone"));
  const auto nowhere = directory_.path() / "gone" / "game.zip";
  EXPECT_EQ(WriteZip(nowhere, {}).code(), StatusCode::kUnavailable);
  EXPECT_EQ(WriteTarGz(nowhere, {}).code(), StatusCode::kUnavailable);
}

TEST(Crc32Test, MatchesTheStandard) {
  EXPECT_EQ(Crc32("123456789"), 0xCBF43926);
  EXPECT_EQ(Crc32("6789", Crc32("12345")), 0xCBF43926);
  EXPECT_EQ(Crc32(""), 0);
}

}  // namespace
}  // namespace moengine
