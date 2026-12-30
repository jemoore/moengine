#include "moengine/runtime/save_data.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <string>

#include "temp_dir.h"

namespace moengine {
namespace {

using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

class SaveDataTest : public testing::Test {
 protected:
  SaveDataTest() { logger_.AddSink(log_); }

  Json ValueOf(const SaveData& data, const char* key) {
    const Json* const value = data.Get(key);
    return value ? *value : Json();
  }

  Logger logger_;
  const std::shared_ptr<MemoryLogSink> log_ =
      std::make_shared<MemoryLogSink>(100);
  TempDir dir_;
  FileSystem files_ = *FileSystem::Open(dir_.path());
};

TEST_F(SaveDataTest, RemembersValues) {
  {
    SaveData data(logger_, &files_);
    EXPECT_EQ(data.Get("score"), nullptr);
    EXPECT_EQ(data.Set("score", 1250), OkStatus());
    EXPECT_EQ(data.Set("names", {"a", "b"}), OkStatus());
    EXPECT_EQ(data.Set("gone", 1), OkStatus());
    data.Flush();
    EXPECT_EQ(data.Set("score", 1300), OkStatus());
    data.Delete("gone");
    data.Delete("never there");
  }
  const SaveData data(logger_, &files_);
  EXPECT_EQ(ValueOf(data, "score"), 1300);
  EXPECT_EQ(ValueOf(data, "names"), Json({"a", "b"}));
  EXPECT_EQ(data.Get("gone"), nullptr);
  EXPECT_THAT(log_->Entries(), IsEmpty());
}

TEST_F(SaveDataTest, WritesOnlyChanges) {
  SaveData data(logger_, &files_);
  data.Flush();
  EXPECT_FALSE(*files_.Exists("save.json"));
  ASSERT_EQ(data.Set("a", 1), OkStatus());
  data.Flush();
  ASSERT_EQ(files_.RemoveFile("save.json"), OkStatus());
  data.Flush();
  EXPECT_FALSE(*files_.Exists("save.json"));
}

TEST_F(SaveDataTest, HasALimit) {
  SaveData data(logger_, nullptr);
  const std::string half(kMaxSaveBytes / 2, 'x');
  EXPECT_EQ(data.Set("a", half), OkStatus());
  EXPECT_EQ(data.Set("a", half), OkStatus());  // Replaces it.
  EXPECT_EQ(data.Set("b", half).code(), StatusCode::kResourceExhausted);
  EXPECT_EQ(data.Get("b"), nullptr);
  EXPECT_EQ(data.Set("a", nullptr), OkStatus());  // Deletes it.
  EXPECT_EQ(data.Get("a"), nullptr);
  EXPECT_EQ(data.Set("b", half), OkStatus());
  EXPECT_EQ(data.Set("", 1).code(), StatusCode::kInvalidArgument);
  EXPECT_FALSE(data.Set("c", std::nan("")).ok());
}

TEST_F(SaveDataTest, KeepsACopyOfDamagedFiles) {
  for (const char* const text :
       {"{", "[]", R"({"format": "moengine.save"})",
        R"({"format": "other", "values": {}})",
        R"({"format": "moengine.save", "values": {"": 1}})"}) {
    ASSERT_EQ(files_.WriteFile("save.json", text), OkStatus());
    const size_t before = log_->Entries().size();
    SaveData data(logger_, &files_);
    ASSERT_THAT(log_->Entries(), SizeIs(before + 1)) << text;
    EXPECT_THAT(log_->Entries().back().message, HasSubstr("damaged"));
    EXPECT_EQ(*files_.ReadFile("save.damaged.json"), text);
    EXPECT_EQ(data.Set("a", 1), OkStatus());
  }
  const SaveData data(logger_, &files_);
  EXPECT_EQ(ValueOf(data, "a"), 1);
}

TEST_F(SaveDataTest, DoesNotReplaceWhatItCannotRead) {
  // Such as a file that is too large, or one without permission.
  const std::string large(3 * kMaxSaveBytes, ' ');
  ASSERT_EQ(files_.WriteFile("save.json", large), OkStatus());
  {
    SaveData data(logger_, &files_);
    EXPECT_EQ(data.Set("a", 1), OkStatus());
    EXPECT_EQ(ValueOf(data, "a"), 1);
  }
  EXPECT_EQ(files_.ReadFile("save.json")->size(), large.size());
  ASSERT_THAT(log_->Entries(), SizeIs(1));
}

}  // namespace
}  // namespace moengine
