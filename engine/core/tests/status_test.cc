#include "moengine/core/status.h"

#include <gtest/gtest.h>

#include <memory>
#include <set>
#include <sstream>
#include <string>

namespace moengine {
namespace {

Status NotFound() { return Status(StatusCode::kNotFound, "no crate"); }

TEST(StatusTest, DefaultIsOk) {
  const Status status;
  EXPECT_TRUE(status.ok());
  EXPECT_EQ(status.code(), StatusCode::kOk);
  EXPECT_EQ(status.ToString(), "ok");
  EXPECT_EQ(status, OkStatus());
}

TEST(StatusTest, ErrorKeepsCodeAndMessage) {
  const Status status = NotFound();
  EXPECT_FALSE(status.ok());
  EXPECT_EQ(status.code(), StatusCode::kNotFound);
  EXPECT_EQ(status.message(), "no crate");
  std::ostringstream stream;
  stream << status;
  EXPECT_EQ(stream.str(), "not_found: no crate");
}

TEST(StatusTest, WithContextPrefixesErrorsOnly) {
  EXPECT_EQ(NotFound().WithContext("loading level").ToString(),
            "not_found: loading level: no crate");
  EXPECT_TRUE(OkStatus().WithContext("loading level").ok());
}

TEST(StatusTest, EveryCodeHasItsOwnName) {
  std::set<std::string_view> names;
  for (int i = 0; i <= static_cast<int>(StatusCode::kInternal); ++i) {
    names.insert(StatusCodeName(static_cast<StatusCode>(i)));
  }
  EXPECT_EQ(names.size(), static_cast<size_t>(StatusCode::kInternal) + 1);
  EXPECT_FALSE(names.contains("unknown"));
}

TEST(StatusDeathTest, ErrorStatusRejectsOkCode) {
  EXPECT_DEATH((void)Status(StatusCode::kOk, "oops"), "needs an error code");
}

TEST(StatusOrTest, HoldsValue) {
  StatusOr<std::string> result = "hello";
  ASSERT_TRUE(result.ok());
  EXPECT_TRUE(result.status().ok());
  EXPECT_EQ(*result, "hello");
  EXPECT_EQ(result->size(), 5u);
  result->append("!");
  EXPECT_EQ(std::as_const(result).value(), "hello!");
}

TEST(StatusOrTest, HoldsError) {
  const StatusOr<int> result = NotFound();
  EXPECT_FALSE(result.ok());
  EXPECT_EQ(result.status(), NotFound());
}

TEST(StatusOrTest, SupportsMoveOnlyTypes) {
  StatusOr<std::unique_ptr<int>> result = std::make_unique<int>(7);
  ASSERT_TRUE(result.ok());
  const std::unique_ptr<int> value = *std::move(result);
  EXPECT_EQ(*value, 7);
}

TEST(StatusOrDeathTest, MisuseAborts) {
  const StatusOr<int> error = NotFound();
  EXPECT_DEATH((void)error.value(), "no crate");
  EXPECT_DEATH((void)StatusOr<int>(OkStatus()), "needs a value or an error");
}

Status FirstError(const Status& first, const Status& second, int& reached) {
  MO_RETURN_IF_ERROR(first);
  ++reached;
  MO_RETURN_IF_ERROR(second);
  ++reached;
  return OkStatus();
}

TEST(StatusMacroTest, ReturnIfErrorStopsAtFirstError) {
  int reached = 0;
  EXPECT_EQ(FirstError(OkStatus(), NotFound(), reached), NotFound());
  EXPECT_EQ(reached, 1);
  EXPECT_TRUE(FirstError(OkStatus(), OkStatus(), reached).ok());
  EXPECT_EQ(reached, 3);
}

StatusOr<int> Add(StatusOr<int> a, StatusOr<int> b) {
  MO_ASSIGN_OR_RETURN(const int first, std::move(a));
  int second = 0;
  MO_ASSIGN_OR_RETURN(second, std::move(b));
  return first + second;
}

TEST(StatusMacroTest, AssignOrReturn) {
  EXPECT_EQ(Add(2, 3).value(), 5);
  EXPECT_EQ(Add(2, NotFound()).status(), NotFound());
}

}  // namespace
}  // namespace moengine
