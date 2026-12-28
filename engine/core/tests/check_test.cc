#include "moengine/core/check.h"

#include <gtest/gtest.h>

#include <string>

namespace moengine {
namespace {

TEST(CheckTest, PassingCheckEvaluatesConditionOnce) {
  int calls = 0;
  MO_CHECK(++calls == 1, "unused");
  EXPECT_EQ(calls, 1);
}

TEST(CheckDeathTest, FailingCheckReportsConditionAndMessage) {
  const std::string name = "crate";
  EXPECT_DEATH(MO_CHECK(name.empty(), "the name is taken"),
               "check failed: name.empty.*: the name is taken");
}

}  // namespace
}  // namespace moengine
