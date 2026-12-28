#include "moengine/editor/asset_meta.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <string>

namespace moengine {
namespace {

using testing::HasSubstr;

constexpr const char* kId = "6f1c0f0e-5f0a-4b43-9d3b-0b9a3f2d7c11";

TEST(AssetMetaTest, SurvivesSaving) {
  const AssetMeta meta{.id = *AssetId::Parse(kId),
                       .settings = {{"scale", 0.5}, {"colliders", "none"}}};
  const auto text = WriteAssetMeta(meta);
  ASSERT_EQ(text.status(), OkStatus());
  const auto parsed = ParseAssetMeta(*text);
  ASSERT_EQ(parsed.status(), OkStatus());
  EXPECT_EQ(parsed->id, meta.id);
  EXPECT_EQ(parsed->settings, meta.settings);
}

TEST(AssetMetaTest, LeavesOutEmptySettings) {
  EXPECT_EQ(*WriteAssetMeta({.id = *AssetId::Parse(kId)}), R"({
  "format": "moengine.asset",
  "id": "6f1c0f0e-5f0a-4b43-9d3b-0b9a3f2d7c11",
  "version": 1
}
)");
}

TEST(AssetMetaTest, RefusesBadFiles) {
  const auto error = [](const std::string& text) {
    return ParseAssetMeta(text).status().ToString();
  };
  const std::string id = std::string(R"("id":")") + kId + "\"";
  const std::string start = R"({"format":"moengine.asset","version":1)";
  EXPECT_EQ(error(start + "," + id + "}"), "ok");
  EXPECT_THAT(error("{"), HasSubstr("invalid_argument"));
  EXPECT_THAT(error("[]"), HasSubstr("not the import settings"));
  EXPECT_THAT(error("{}"), HasSubstr("not the import settings"));
  const std::string no_version = R"({"format":"moengine.asset"})";
  EXPECT_THAT(error(no_version), HasSubstr("whole number from 1"));
  const std::string newer = R"({"format":"moengine.asset","version":2})";
  EXPECT_THAT(error(newer), HasSubstr("newer engine"));
  EXPECT_THAT(error(start + "}"), HasSubstr("needs an ID"));
  EXPECT_THAT(error(start + R"(,"id":3})"), HasSubstr("must be a string"));
  EXPECT_THAT(error(start + R"(,"id":"x"})"), HasSubstr("invalid_argument"));
  EXPECT_THAT(error(start + "," + id + R"(,"settings":[]})"),
              HasSubstr("must be an object"));
  EXPECT_THAT(error(start + "," + id + R"(,"extra":1})"),
              HasSubstr("unknown key \"extra\""));
}

}  // namespace
}  // namespace moengine
