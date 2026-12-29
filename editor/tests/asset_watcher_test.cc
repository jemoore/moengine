#include "moengine/editor/asset_watcher.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "temp_dir.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

// Gives the content of the file, or of another file if it is "use <path>".
class TextImporter : public Importer {
 public:
  explicit TextImporter(int& imports) : imports_(imports) {}

  std::string_view name() const override { return "text"; }
  uint32_t version() const override { return 1; }
  std::vector<std::string> extensions() const override { return {".txt"}; }

  StatusOr<ImportResult> Import(ImportContext& context) const override {
    ++imports_;
    std::string text(context.source());
    if (text == "fail") return Status(StatusCode::kInvalidArgument, text);
    if (text.starts_with("use ")) {
      MO_ASSIGN_OR_RETURN(text, context.ReadDependency(text.substr(4)));
    }
    ImportResult result;
    result.assets.push_back(
        {.key = "",
         .type = AssetType::kScript,
         .file = EncodeCookedFile(AssetType::kScript, 1, text)});
    return result;
  }

 private:
  int& imports_;
};

class AssetWatcherTest : public testing::Test {
 protected:
  AssetWatcherTest() {
    pipeline_.AddImporter(std::make_unique<TextImporter>(imports_));
  }

  void Write(const std::string& path, const std::string& text) {
    ASSERT_EQ(files_.WriteFile(path, text), OkStatus());
  }

  // Everything that happens during this many scans, if no more files change.
  std::vector<StatusOr<RefreshReport>> Watch(AssetWatcher& watcher, int scans) {
    std::vector<StatusOr<RefreshReport>> reports;
    for (int i = 0; i < scans; ++i) {
      now_ += AssetWatcher::kInterval;
      // Starts the scan, finishes it, and finishes an import.
      for (int k = 0; k < 3; ++k) {
        auto report = watcher.Update(now_);
        if (report) reports.push_back(*std::move(report));
      }
    }
    return reports;
  }

  TempDir dir_;
  FileSystem files_ = *FileSystem::Open(dir_.path());
  int imports_ = 0;
  AssetPipeline pipeline_{files_};
  JobSystem jobs_{0};  // Runs them during Update.
  AssetWatcher::Clock::time_point now_;
};

TEST_F(AssetWatcherTest, ImportsChanges) {
  AssetWatcher watcher(files_, pipeline_, jobs_);
  EXPECT_THAT(Watch(watcher, 3), IsEmpty());  // No assets directory yet.

  Write("assets/a.txt", "one");
  auto reports = Watch(watcher, 5);
  ASSERT_THAT(reports, SizeIs(1));
  ASSERT_EQ(reports[0].status(), OkStatus());
  EXPECT_THAT(reports[0]->imported, ElementsAre("assets/a.txt"));
  ASSERT_THAT(pipeline_.List(), SizeIs(1));
  const AssetId id = pipeline_.List()[0]->id;

  Write("assets/a.txt", "three");
  reports = Watch(watcher, 5);
  ASSERT_THAT(reports, SizeIs(1));
  EXPECT_THAT(reports[0]->changed, ElementsAre(id));
  EXPECT_THAT(*pipeline_.Load(id), HasSubstr("three"));

  ASSERT_EQ(files_.RemoveFile("assets/a.txt"), OkStatus());
  reports = Watch(watcher, 5);
  ASSERT_THAT(reports, SizeIs(1));
  EXPECT_THAT(reports[0]->changed, ElementsAre(id));
  EXPECT_THAT(pipeline_.List(), IsEmpty());
}

TEST_F(AssetWatcherTest, WaitsUntilAFileStaysTheSame) {
  AssetWatcher watcher(files_, pipeline_, jobs_);
  std::string text;
  for (int i = 0; i < 5; ++i) {
    text += "more";
    Write("assets/a.txt", text);
    EXPECT_THAT(Watch(watcher, 1), IsEmpty());
  }
  EXPECT_THAT(Watch(watcher, 1), SizeIs(1));
}

TEST_F(AssetWatcherTest, LooksOnlyOncePerInterval) {
  AssetWatcher watcher(files_, pipeline_, jobs_);
  Write("assets/a.txt", "one");
  for (int i = 0; i < 100; ++i) {
    now_ += AssetWatcher::kInterval / 100;
    EXPECT_FALSE(watcher.Update(now_).has_value());
  }
  EXPECT_THAT(Watch(watcher, 1), SizeIs(1));
}

TEST_F(AssetWatcherTest, FollowsFilesOutsideOfTheAssets) {
  AssetWatcher watcher(files_, pipeline_, jobs_);
  Write("assets/a.txt", "use ../shared/b.bin");
  auto reports = Watch(watcher, 5);
  ASSERT_THAT(reports, SizeIs(1));
  ASSERT_THAT(reports[0]->problems, SizeIs(1));
  EXPECT_THAT(reports[0]->problems[0].message, HasSubstr("shared/b.bin"));

  Write("shared/b.bin", "one");
  reports = Watch(watcher, 5);
  ASSERT_THAT(reports, SizeIs(1));
  EXPECT_THAT(reports[0]->problems, IsEmpty());
  Write("shared/b.bin", "three");
  reports = Watch(watcher, 5);
  ASSERT_THAT(reports, SizeIs(1));
  EXPECT_THAT(*pipeline_.Load(pipeline_.List()[0]->id), HasSubstr("three"));
}

TEST_F(AssetWatcherTest, ReportsErrorsOnceAndRecovers) {
  AssetWatcher watcher(files_, pipeline_, jobs_);
  // A file instead of the directory.
  Write("assets", "");
  for (int round = 0; round < 2; ++round) {
    auto reports = Watch(watcher, 5);
    ASSERT_THAT(reports, SizeIs(1));
    EXPECT_FALSE(reports[0].ok());

    ASSERT_EQ(files_.RemoveFile("assets"), OkStatus());
    Write("assets/a.txt", "round " + std::to_string(round));
    reports = Watch(watcher, 5);
    ASSERT_THAT(reports, SizeIs(1));
    EXPECT_EQ(reports[0].status(), OkStatus());
    std::filesystem::remove_all(dir_.path() / "assets");
    Write("assets", "");
  }
}

TEST_F(AssetWatcherTest, RecoversWhenTheSameFilesComeBack) {
  namespace fs = std::filesystem;
  AssetWatcher watcher(files_, pipeline_, jobs_);
  Write("assets/a.txt", "one");
  EXPECT_THAT(Watch(watcher, 5), SizeIs(1));
  for (int round = 0; round < 2; ++round) {
    fs::rename(dir_.path() / "assets", dir_.path() / "elsewhere");
    Write("assets", "");
    const auto reports = Watch(watcher, 5);
    ASSERT_THAT(reports, SizeIs(1)) << round;
    EXPECT_FALSE(reports[0].ok());
    ASSERT_EQ(files_.RemoveFile("assets"), OkStatus());
    fs::rename(dir_.path() / "elsewhere", dir_.path() / "assets");
    // The assets are the same as before.
    EXPECT_THAT(Watch(watcher, 5), IsEmpty());
  }
}

TEST_F(AssetWatcherTest, DoesNotRepeatFailedImports) {
  AssetWatcher watcher(files_, pipeline_, jobs_);
  Write("assets/a.txt", "fail");
  EXPECT_THAT(Watch(watcher, 5), SizeIs(1));
  const int imports = imports_;
  EXPECT_THAT(Watch(watcher, 10), IsEmpty());
  EXPECT_EQ(imports_, imports);
}

// Mostly for the tsan preset.
TEST_F(AssetWatcherTest, WorksWithThreads) {
  JobSystem jobs(1);
  Write("assets/a.txt", "one");
  ASSERT_EQ(pipeline_.Refresh().status(), OkStatus());
  const AssetId id = pipeline_.List()[0]->id;
  AssetWatcher watcher(files_, pipeline_, jobs);
  Write("assets/a.txt", "three");
  std::string loaded;
  const auto start = std::chrono::steady_clock::now();
  while (loaded.find("three") == std::string::npos) {
    ASSERT_LT(std::chrono::steady_clock::now() - start,
              std::chrono::seconds(30));
    now_ += AssetWatcher::kInterval;
    const auto report = watcher.Update(now_);
    if (report) {
      ASSERT_EQ(report->status(), OkStatus());
    }
    // Used while the job may be running.
    const auto file = pipeline_.Load(id);
    ASSERT_EQ(file.status(), OkStatus());
    loaded = *file;
    ASSERT_THAT(pipeline_.List(), SizeIs(1));
    std::this_thread::yield();
  }
}

TEST_F(AssetWatcherTest, StopsAtAnyTime) {
  Write("assets/a.txt", "one");
  for (int updates = 0; updates < 8; ++updates) {
    JobSystem jobs(1);
    AssetWatcher watcher(files_, pipeline_, jobs);
    for (int i = 0; i < updates; ++i) {
      now_ += AssetWatcher::kInterval;
      static_cast<void>(watcher.Update(now_));
    }
  }
}

}  // namespace
}  // namespace moengine
