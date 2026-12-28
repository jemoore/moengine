#include "moengine/reflect/suggest.h"

#include <gtest/gtest.h>

#include <array>

namespace moengine {
namespace {

constexpr std::array<std::string_view, 4> kNames = {"color", "intensity",
                                                    "range", "x"};

TEST(DidYouMeanTest, FindsTheClosestName) {
  EXPECT_EQ(DidYouMean("colour", kNames), "; did you mean \"color\"?");
  EXPECT_EQ(DidYouMean("Range", kNames), "; did you mean \"range\"?");
  EXPECT_EQ(DidYouMean("intesnity", kNames), "; did you mean \"intensity\"?");
}

TEST(DidYouMeanTest, SaysNothingWithoutASimilarName) {
  EXPECT_EQ(DidYouMean("velocity", kNames), "");
  EXPECT_EQ(DidYouMean("", kNames), "");
  EXPECT_EQ(DidYouMean("y", kNames), "");
  EXPECT_EQ(DidYouMean("color", {}), "");
  EXPECT_EQ(DidYouMean(std::string(1'000'000, 'c'), kNames), "");
}

}  // namespace
}  // namespace moengine
