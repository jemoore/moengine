#include "moengine/core/json.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <limits>
#include <string>

namespace moengine {
namespace {

using ::testing::HasSubstr;

std::string Nested(int depth) {
  return std::string(static_cast<size_t>(depth), '[') +
         std::string(static_cast<size_t>(depth), ']');
}

TEST(ParseJsonTest, ParsesDocument) {
  const StatusOr<Json> json = ParseJson(R"({"a": [1, 2.5, "x", null, true]})");
  ASSERT_TRUE(json.ok()) << json.status();
  EXPECT_EQ((*json)["a"][0], 1);
  EXPECT_EQ((*json)["a"][2], "x");
}

TEST(ParseJsonTest, ReportsPositionOfError) {
  const StatusOr<Json> json = ParseJson("{\n  \"a\": oops\n}");
  EXPECT_EQ(json.status().code(), StatusCode::kInvalidArgument);
  EXPECT_THAT(json.status().message(), HasSubstr("line 2"));
}

TEST(ParseJsonTest, RejectsInvalidDocuments) {
  for (const std::string_view text : {"", "{", "[1,]", "{} {}", "// comment\n1",
                                      "NaN", "1e999", "\"\xFF\"", "'a'"}) {
    EXPECT_EQ(ParseJson(text).status().code(), StatusCode::kInvalidArgument)
        << text;
  }
}

TEST(ParseJsonTest, ErrorsCanBeWrittenAsJson) {
  for (const std::string_view text :
       {"\xFF", "\"\xFF\"", "[\"\xC3", "{\"\xE2("}) {
    const Status status = ParseJson(text).status();
    ASSERT_FALSE(status.ok());
    EXPECT_TRUE(WriteJson(status.message(), JsonStyle::kCompact).ok());
  }
}

TEST(ParseJsonTest, RejectsRepeatedKeys) {
  const StatusOr<Json> json = ParseJson(R"({"a": {"b": 1, "b": 2}})");
  EXPECT_THAT(json.status().message(), HasSubstr("repeated key \"b\""));
}

TEST(ParseJsonTest, AllowsSameKeyInDifferentObjects) {
  EXPECT_TRUE(ParseJson(R"([{"a": {"a": 1}}, {"a": 2}])").ok());
}

TEST(ParseJsonTest, BuildsNestedValuesInOrder) {
  const std::string text =
      R"({"a":[[],[1,[2,{"b":{}}],3],{}],"c":{"d":[4],"e":-5},"f":"g"})";
  const StatusOr<Json> json = ParseJson(text);
  ASSERT_TRUE(json.ok()) << json.status();
  EXPECT_EQ(json->dump(), text);
  EXPECT_EQ(*ParseJson("7"), 7);
}

// With quadratic time, this would exceed the time limit of the test.
TEST(ParseJsonTest, ParsesLongListsInLinearTime) {
  constexpr size_t kCount = 500'000;
  std::string text = "[{}";
  for (size_t i = 1; i < kCount; ++i) text += ",{}";
  text += ']';
  const StatusOr<Json> json = ParseJson(text);
  ASSERT_TRUE(json.ok()) << json.status();
  EXPECT_EQ(json->size(), kCount);
}

TEST(ParseJsonTest, LimitsDepth) {
  EXPECT_TRUE(ParseJson(Nested(kMaxJsonDepth)).ok());
  EXPECT_FALSE(ParseJson(Nested(kMaxJsonDepth + 1)).ok());
  EXPECT_FALSE(ParseJson(std::string(1'000'000, '[')).ok());
}

TEST(ParseJsonTest, IgnoresBracketsInStringsWhenLimitingDepth) {
  const std::string text = "[\"\\\"" + std::string(1000, '[') + "\"]";
  EXPECT_TRUE(ParseJson(text).ok());
}

TEST(WriteJsonTest, IsDeterministicAndSorted) {
  const Json json = {{"b", 1}, {"a", {1, 2}}};
  EXPECT_EQ(WriteJson(json, JsonStyle::kCompact).value(),
            R"({"a":[1,2],"b":1})");
  EXPECT_EQ(WriteJson(json, JsonStyle::kPretty).value(),
            "{\n  \"a\": [\n    1,\n    2\n  ],\n  \"b\": 1\n}\n");
}

TEST(WriteJsonTest, RoundTripsNumbersExactly) {
  for (const double number :
       {0.1, -0.0, 1.0 / 3.0, std::numeric_limits<double>::max(),
        std::numeric_limits<double>::denorm_min()}) {
    const std::string text = WriteJson(number, JsonStyle::kCompact).value();
    EXPECT_EQ(ParseJson(text)->get<double>(), number) << text;
  }
}

TEST(WriteJsonTest, RejectsUnrepresentableValues) {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double infinity = std::numeric_limits<double>::infinity();
  EXPECT_FALSE(WriteJson({{"a", {nan}}}, JsonStyle::kCompact).ok());
  EXPECT_FALSE(WriteJson(infinity, JsonStyle::kCompact).ok());
  EXPECT_FALSE(WriteJson("\xFF", JsonStyle::kCompact).ok());
}

TEST(WriteJsonTest, NeverWritesWhatCannotBeReadBack) {
  Json json = 1;
  for (int i = 0; i < kMaxJsonDepth; ++i) json = Json::array({json});
  const StatusOr<std::string> text = WriteJson(json, JsonStyle::kCompact);
  ASSERT_TRUE(text.ok()) << text.status();
  EXPECT_TRUE(ParseJson(*text).ok());
  EXPECT_FALSE(WriteJson(Json::array({json}), JsonStyle::kCompact).ok());
}

}  // namespace
}  // namespace moengine
