#include "moengine/editor/asset_pipeline.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "moengine/core/job_system.h"
#include "temp_dir.h"

namespace moengine {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;
using testing::UnorderedElementsAre;

// Reads lines such as "asset <key> <text>", "include <key> <path>",
// "warn <text>" and "fail". The key "main" stands for the main asset.
class LineImporter : public Importer {
 public:
  explicit LineImporter(int& imports, uint32_t version = 1)
      : imports_(imports), version_(version) {}

  std::string_view name() const override { return "line"; }
  uint32_t version() const override { return version_; }
  std::vector<std::string> extensions() const override { return {".line"}; }

  StatusOr<ImportResult> Import(ImportContext& context) const override {
    ++imports_;
    ImportResult result;
    std::istringstream lines{std::string(context.source())};
    std::string line;
    while (std::getline(lines, line)) {
      std::istringstream words(line);
      std::string command;
      std::string key;
      std::string text;
      words >> command;
      if (command == "fail") {
        return Status(StatusCode::kInvalidArgument, "told to fail");
      }
      if (command == "warn") {
        words >> text;
        result.warnings.push_back(text);
        continue;
      }
      words >> key >> text;
      if (command == "include") {
        MO_ASSIGN_OR_RETURN(text, context.ReadDependency(text));
      }
      result.assets.push_back(
          {.key = key == "main" ? "" : key,
           .type = AssetType::kScript,
           .file = EncodeCookedFile(AssetType::kScript, version_,
                                    text + context.settings().dump())});
    }
    return result;
  }

 private:
  int& imports_;
  uint32_t version_;
};

class AssetPipelineTest : public testing::Test {
 protected:
  AssetPipelineTest() { Restart(); }

  // As if the editor had been closed and opened again.
  void Restart(uint32_t importer_version = 1) {
    pipeline_ = std::make_unique<AssetPipeline>(files_);
    pipeline_->AddImporter(
        std::make_unique<LineImporter>(imports_, importer_version));
  }

  void Write(const std::string& path, const std::string& text) {
    ASSERT_EQ(files_.WriteFile(path, text), OkStatus());
  }
  void Move(const std::string& from, const std::string& to) {
    std::filesystem::rename(dir_.path() / from, dir_.path() / to);
  }

  RefreshReport Refresh() {
    imports_ = 0;
    auto report = pipeline_->Refresh();
    EXPECT_EQ(report.status(), OkStatus());
    return report.ok() ? *std::move(report) : RefreshReport();
  }

  AssetId IdOf(const std::string& path) {
    for (const AssetInfo* asset : pipeline_->List()) {
      if (asset->path == path) return asset->id;
    }
    ADD_FAILURE() << "no asset " << path;
    return {};
  }

  // The text in a cooked asset, or the error.
  std::string TextOf(const AssetId& id, uint32_t version = 1) {
    const auto file = pipeline_->Load(id);
    if (!file.ok()) return file.status().ToString();
    const auto payload = DecodeCookedFile(*file, AssetType::kScript, version);
    return payload.ok() ? std::string(*payload) : payload.status().ToString();
  }

  std::vector<std::string> CachedObjects() {
    return *files_.ListFiles(".moengine/cache/objects");
  }

  TempDir dir_;
  FileSystem files_ = *FileSystem::Open(dir_.path());
  int imports_ = 0;
  std::unique_ptr<AssetPipeline> pipeline_;
};

TEST_F(AssetPipelineTest, AcceptsAnEmptyProject) {
  const RefreshReport report = Refresh();
  EXPECT_THAT(report.imported, IsEmpty());
  EXPECT_THAT(report.problems, IsEmpty());
  EXPECT_THAT(pipeline_->List(), IsEmpty());
}

TEST_F(AssetPipelineTest, ImportsNewFiles) {
  Write("assets/a.LINE", "asset main one\nasset part two");
  Write("assets/readme.txt", "ignored");
  Write("assets/.hidden/b.line", "fail");
  const RefreshReport report = Refresh();
  EXPECT_THAT(report.imported, ElementsAre("assets/a.LINE"));
  EXPECT_THAT(report.problems, IsEmpty());
  const AssetId main = IdOf("a.LINE");
  const AssetId part = IdOf("a.LINE#part");
  EXPECT_THAT(report.changed, UnorderedElementsAre(main, part));
  EXPECT_EQ(TextOf(main), "one{}");
  EXPECT_EQ(TextOf(part), "two{}");
  ASSERT_NE(pipeline_->Find(part), nullptr);
  EXPECT_EQ(pipeline_->Find(part)->type, AssetType::kScript);
  EXPECT_EQ(pipeline_->Find(AssetId::Random()), nullptr);
  EXPECT_THAT(TextOf(AssetId::Random()), HasSubstr("not_found"));
}

// Mostly for the tsan preset. ApplyRefresh deletes the files of old versions.
TEST_F(AssetPipelineTest, TheLongestExtensionCounts) {
  // Always fails, with its extension as the message.
  class Failing : public Importer {
   public:
    explicit Failing(std::string extension)
        : extension_(std::move(extension)) {}
    std::string_view name() const override { return extension_; }
    uint32_t version() const override { return 1; }
    std::vector<std::string> extensions() const override {
      return {extension_};
    }
    StatusOr<ImportResult> Import(ImportContext& /*context*/) const override {
      return Status(StatusCode::kInvalidArgument, "by <" + extension_ + ">");
    }

   private:
    const std::string extension_;
  };
  AssetPipeline pipeline(files_);
  for (const char* const extension : {".y", ".x.y", ".z.x.y"}) {
    pipeline.AddImporter(std::make_unique<Failing>(extension));
  }
  for (const auto& [name, extension] :
       {std::pair("a.y", ".y"), std::pair("b.X.y", ".x.y"),
        std::pair("c.z.x.y", ".z.x.y"), std::pair("d.zx.y", ".y")}) {
    ASSERT_EQ(files_.WriteFile(std::string("assets/") + name, ""), OkStatus());
    const auto report = pipeline.Refresh();
    ASSERT_EQ(report.status(), OkStatus());
    ASSERT_FALSE(report->problems.empty()) << name;
    EXPECT_THAT(report->problems.back().message,
                HasSubstr(std::string("by <") + extension + ">"))
        << name;
  }
}

TEST_F(AssetPipelineTest, JobsCanLoadDuringARefresh) {
  Write("assets/a.line", "asset main 0");
  Refresh();
  const AssetId id = IdOf("a.line");
  std::atomic<bool> is_finished = false;
  std::atomic<int> loads = 0;
  std::atomic<int> failures = 0;
  {
    JobSystem jobs(3);
    for (int i = 0; i < 3; ++i) {
      jobs.Submit([&] {
        do {
          failures += pipeline_->Load(id).ok() ? 0 : 1;
          ++loads;
        } while (!is_finished);
      });
    }
    for (int i = 1; i <= 30; ++i) {
      Write("assets/a.line", "asset main " + std::to_string(i));
      Refresh();
    }
    is_finished = true;
  }
  EXPECT_GE(loads, 3);
  EXPECT_EQ(failures, 0);
  EXPECT_EQ(TextOf(id), "30{}");
}

TEST_F(AssetPipelineTest, DoesNoWorkTwice) {
  Write("assets/a.line", "asset main x\nwarn careful");
  Write("assets/none.line", "");
  Refresh();
  EXPECT_EQ(imports_, 2);
  RefreshReport report = Refresh();
  EXPECT_EQ(imports_, 0);
  EXPECT_THAT(report.imported, IsEmpty());
  EXPECT_THAT(report.changed, IsEmpty());
  // Warnings are still true, so they are repeated.
  EXPECT_THAT(report.problems,
              ElementsAre(AssetProblem{"assets/a.line", false, "careful"}));

  const AssetId id = IdOf("a.line");
  Restart();
  report = Refresh();
  EXPECT_EQ(imports_, 0);
  EXPECT_THAT(report.problems, SizeIs(1));
  EXPECT_EQ(IdOf("a.line"), id);
}

TEST_F(AssetPipelineTest, ImportsAgainWhenAnInputChanges) {
  Write("assets/a.line", "asset main x\nasset part y");
  Refresh();
  const AssetId main = IdOf("a.line");

  Write("assets/a.line", "asset main z\nasset part y");
  EXPECT_THAT(Refresh().changed, ElementsAre(main));
  EXPECT_EQ(TextOf(main), "z{}");

  AssetMeta meta = *ParseAssetMeta(*files_.ReadFile("assets/a.line.meta"));
  meta.settings["scale"] = 2;
  Write("assets/a.line.meta", *WriteAssetMeta(meta));
  EXPECT_THAT(Refresh().changed, SizeIs(2));
  EXPECT_EQ(TextOf(main), "z{\"scale\":2}");

  Restart(/*importer_version=*/2);
  Refresh();
  EXPECT_EQ(imports_, 1);
  EXPECT_EQ(TextOf(main, 2), "z{\"scale\":2}");
}

TEST_F(AssetPipelineTest, FollowsDependencies) {
  Write("assets/sub/a.line", "include main ../b.txt");
  RefreshReport report = Refresh();
  ASSERT_THAT(report.problems, SizeIs(1));
  EXPECT_TRUE(report.problems[0].is_error);
  EXPECT_THAT(report.problems[0].message, HasSubstr("not_found"));

  Write("assets/b.txt", "one");
  EXPECT_THAT(Refresh().problems, IsEmpty());
  const AssetId id = IdOf("sub/a.line");
  EXPECT_EQ(TextOf(id), "one{}");
  Refresh();
  EXPECT_EQ(imports_, 0);

  Write("assets/b.txt", "two");
  EXPECT_THAT(Refresh().changed, ElementsAre(id));
  EXPECT_EQ(TextOf(id), "two{}");

  Write("assets/sub/a.line", "include main ../../../secret");
  EXPECT_THAT(Refresh().problems[0].message, HasSubstr("permission_denied"));
}

TEST_F(AssetPipelineTest, KeepsThePreviousResultWhenAnImportFails) {
  Write("assets/a.line", "asset main good");
  Refresh();
  const AssetId id = IdOf("a.line");
  Write("assets/a.line", "asset main half\nfail");
  RefreshReport report = Refresh();
  EXPECT_THAT(report.changed, IsEmpty());
  EXPECT_THAT(report.problems,
              ElementsAre(AssetProblem{"assets/a.line", true,
                                       "invalid_argument: told to fail"}));
  EXPECT_EQ(TextOf(id), "good{}");

  Restart();
  report = Refresh();
  EXPECT_THAT(report.problems, SizeIs(1));
  EXPECT_EQ(TextOf(id), "good{}");

  Write("assets/a.line", "asset main better");
  EXPECT_THAT(Refresh().changed, ElementsAre(id));
  EXPECT_EQ(TextOf(id), "better{}");
}

TEST_F(AssetPipelineTest, KeepsIdsWhenFilesMove) {
  Write("assets/a.line", "asset main x\nasset part y");
  Refresh();
  const AssetId part = IdOf("a.line#part");
  std::filesystem::create_directory(dir_.path() / "assets/sub");
  Move("assets/a.line", "assets/sub/b.line");
  Move("assets/a.line.meta", "assets/sub/b.line.meta");
  const RefreshReport report = Refresh();
  EXPECT_EQ(imports_, 0);
  EXPECT_THAT(report.changed, IsEmpty());
  EXPECT_EQ(IdOf("sub/b.line#part"), part);
}

TEST_F(AssetPipelineTest, GivesCopiesTheirOwnId) {
  Write("assets/m.line", "asset main x");
  Refresh();
  const AssetId original = IdOf("m.line");
  // One is found before the original, and the other after it.
  for (const std::string copy : {"assets/a.line", "assets/z.line"}) {
    Write(copy, "asset main x");
    Write(copy + ".meta", *files_.ReadFile("assets/m.line.meta"));
  }
  const RefreshReport report = Refresh();
  ASSERT_THAT(report.problems, SizeIs(2));
  EXPECT_EQ(report.problems[0].path, "assets/a.line");
  EXPECT_EQ(report.problems[1].path, "assets/z.line");
  EXPECT_FALSE(report.problems[0].is_error);
  EXPECT_EQ(IdOf("m.line"), original);
  EXPECT_NE(IdOf("a.line"), original);
  EXPECT_NE(IdOf("z.line"), original);
  EXPECT_NE(IdOf("a.line"), IdOf("z.line"));
  // It is settled, also in the files.
  const AssetId copy = IdOf("a.line");
  Restart();
  EXPECT_THAT(Refresh().problems, IsEmpty());
  EXPECT_EQ(IdOf("a.line"), copy);
}

TEST_F(AssetPipelineTest, NeverReplacesADamagedMetaFile) {
  Write("assets/a.line", "asset main x");
  Refresh();
  const std::string meta = *files_.ReadFile("assets/a.line.meta");
  const AssetId id = IdOf("a.line");
  Write("assets/a.line.meta", "<<<<<<< merge conflict");
  const RefreshReport report = Refresh();
  ASSERT_THAT(report.problems, SizeIs(1));
  EXPECT_THAT(report.problems[0].message, HasSubstr("its .meta file"));
  EXPECT_EQ(*files_.ReadFile("assets/a.line.meta"), "<<<<<<< merge conflict");

  Write("assets/a.line.meta", meta);
  EXPECT_THAT(Refresh().problems, IsEmpty());
  // The cache was kept in the meantime.
  EXPECT_EQ(imports_, 0);
  EXPECT_EQ(IdOf("a.line"), id);
}

TEST_F(AssetPipelineTest, RemovesDeletedAssetsAndTheirCache) {
  Write("assets/a.line", "asset main x");
  Write("assets/b.line", "asset main y");
  Refresh();
  const AssetId a = IdOf("a.line");
  EXPECT_THAT(CachedObjects(), SizeIs(2));
  ASSERT_EQ(files_.RemoveFile("assets/a.line"), OkStatus());
  const RefreshReport report = Refresh();
  EXPECT_THAT(report.changed, ElementsAre(a));
  EXPECT_THAT(report.problems, SizeIs(1));  // The .meta file is still there.
  EXPECT_EQ(pipeline_->Find(a), nullptr);
  EXPECT_THAT(CachedObjects(), SizeIs(1));
}

TEST_F(AssetPipelineTest, RepairsTheCache) {
  Write("assets/a.line", "asset main x");
  Refresh();
  const AssetId id = IdOf("a.line");
  const std::string object = CachedObjects()[0];
  const std::string record =
      ".moengine/cache/records/" + id.ToString() + ".json";

  Write(object, "damaged");
  EXPECT_EQ(TextOf(id), "x{}");
  ASSERT_EQ(files_.RemoveFile(object), OkStatus());
  EXPECT_EQ(TextOf(id), "x{}");

  ASSERT_EQ(files_.RemoveFile(object), OkStatus());
  EXPECT_THAT(Refresh().imported, SizeIs(1));

  const std::string valid = *files_.ReadFile(record);
  for (size_t length = 0; length + 2 < valid.size(); length += 7) {
    Write(record, valid.substr(0, length));
    EXPECT_THAT(Refresh().problems, IsEmpty()) << length;
    EXPECT_EQ(imports_, 1) << length;
    EXPECT_EQ(*files_.ReadFile(record), valid) << length;
  }
  for (const std::string bad : {"[]", "{}", "3"}) {
    Write(record, bad);
    EXPECT_THAT(Refresh().problems, IsEmpty()) << bad;
    EXPECT_EQ(imports_, 1) << bad;
  }

  std::filesystem::remove_all(dir_.path() / ".moengine");
  EXPECT_THAT(Refresh().changed, IsEmpty());
  EXPECT_EQ(TextOf(id), "x{}");
}

TEST_F(AssetPipelineTest, DoesNotLoadWhatHasChangedMeanwhile) {
  Write("assets/a.line", "asset main x");
  Refresh();
  const AssetId id = IdOf("a.line");
  Write("assets/a.line", "asset main y");
  EXPECT_EQ(TextOf(id), "x{}");
  ASSERT_EQ(files_.RemoveFile(CachedObjects()[0]), OkStatus());
  EXPECT_THAT(TextOf(id), HasSubstr("refresh first"));
  Refresh();
  EXPECT_EQ(TextOf(id), "y{}");
}

TEST_F(AssetPipelineTest, ReadsOnlyFilesThatMayHaveChanged) {
  namespace fs = std::filesystem;
  const fs::path path = dir_.path() / "assets/a.line";
  const auto refresh = [&] {
    const auto report = pipeline_->Refresh();
    EXPECT_EQ(report.status(), OkStatus());
    return report.ok() ? report->imported.size() : 0;
  };
  // Just written. The next change could give the same size and time.
  ASSERT_EQ(files_.WriteFile("assets/a.line", "asset main one"), OkStatus());
  EXPECT_EQ(refresh(), 1);
  fs::file_time_type time = fs::last_write_time(path);
  EXPECT_EQ(refresh(), 0);
  ASSERT_EQ(files_.WriteFile("assets/a.line", "asset main two"), OkStatus());
  fs::last_write_time(path, time);
  EXPECT_EQ(refresh(), 1);

  // Written long ago. The same size and time now mean the same content.
  time -= std::chrono::hours(1);
  fs::last_write_time(path, time);
  EXPECT_EQ(refresh(), 0);
  ASSERT_EQ(files_.WriteFile("assets/a.line", "asset main six"), OkStatus());
  fs::last_write_time(path, time);
  EXPECT_EQ(refresh(), 0);
  fs::last_write_time(path, time + std::chrono::seconds(1));
  EXPECT_EQ(refresh(), 1);
}

TEST_F(AssetPipelineTest, ChangesNothingBeforeARefreshIsApplied) {
  ASSERT_EQ(files_.WriteFile("assets/a.line", "asset main one"), OkStatus());
  ASSERT_EQ(pipeline_->Refresh().status(), OkStatus());
  const AssetId id = pipeline_->List()[0]->id;
  const std::string before = *pipeline_->Load(id);
  ASSERT_EQ(files_.WriteFile("assets/a.line", "asset main two\nasset b x"),
            OkStatus());
  auto prepared = pipeline_->PrepareRefresh();
  ASSERT_EQ(prepared.status(), OkStatus());
  EXPECT_THAT(pipeline_->List(), SizeIs(1));
  EXPECT_EQ(*pipeline_->Load(id), before);
  const RefreshReport report = pipeline_->ApplyRefresh(*std::move(prepared));
  EXPECT_THAT(report.changed, SizeIs(2));
  EXPECT_THAT(pipeline_->List(), SizeIs(2));
  EXPECT_NE(*pipeline_->Load(id), before);
}

TEST_F(AssetPipelineTest, RefusesRepeatedKeys) {
  Write("assets/a.line", "asset p x\nasset p y");
  const RefreshReport report = Refresh();
  ASSERT_THAT(report.problems, SizeIs(1));
  EXPECT_THAT(report.problems[0].message, HasSubstr("repeats the key \"p\""));
}

using AssetPipelineDeathTest = AssetPipelineTest;

TEST_F(AssetPipelineDeathTest, RefusesConflictingImporters) {
  EXPECT_DEATH(pipeline_->AddImporter(std::make_unique<LineImporter>(imports_)),
               "repeated importer name");
}

}  // namespace
}  // namespace moengine
