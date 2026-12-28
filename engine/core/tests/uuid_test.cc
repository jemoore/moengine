#include "moengine/core/uuid.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <set>
#include <string>
#include <type_traits>
#include <unordered_set>

namespace moengine {
namespace {

constexpr std::string_view kText = "6f1c0f0e-5f0a-4b43-9d3b-0b9a3f2d7c11";

TEST(UuidTest, DefaultIsNil) {
  EXPECT_TRUE(Uuid().is_nil());
  EXPECT_EQ(Uuid().ToString(), "00000000-0000-0000-0000-000000000000");
}

TEST(UuidTest, ParseAndFormatRoundTrip) {
  const StatusOr<Uuid> uuid = Uuid::Parse(kText);
  ASSERT_TRUE(uuid.ok()) << uuid.status();
  EXPECT_FALSE(uuid->is_nil());
  EXPECT_EQ(uuid->bytes()[0], 0x6f);
  EXPECT_EQ(uuid->bytes()[15], 0x11);
  EXPECT_EQ(uuid->ToString(), kText);
}

TEST(UuidTest, ParseAcceptsUpperCase) {
  const StatusOr<Uuid> upper =
      Uuid::Parse("6F1C0F0E-5F0A-4B43-9D3B-0B9A3F2D7C11");
  ASSERT_TRUE(upper.ok());
  EXPECT_EQ(upper->ToString(), kText);
}

TEST(UuidTest, ParseRejectsMalformedText) {
  for (const std::string_view text : {
           "",
           "6f1c0f0e",
           "6f1c0f0e5f0a4b439d3b0b9a3f2d7c11",
           "{6f1c0f0e-5f0a-4b43-9d3b-0b9a3f2d7c}",
           "6f1c0f0e-5f0a-4b43-9d3b-0b9a3f2d7c1",
           "6f1c0f0e-5f0a-4b43-9d3b-0b9a3f2d7c111",
           "6f1c0f0e-5f0a-4b43-9d3b-0b9a3f2d7c1g",
           "6f1c0f0e-5f0a-4b43-9d3b00b9a3f2d7c11",
           "6f1c0f0-e5f0a-4b43-9d3b-0b9a3f2d7c11",
       }) {
    const StatusOr<Uuid> uuid = Uuid::Parse(text);
    EXPECT_EQ(uuid.status().code(), StatusCode::kInvalidArgument) << text;
  }
}

TEST(UuidTest, RandomIsVersion4AndUnique) {
  std::unordered_set<Uuid> seen;
  for (int i = 0; i < 1000; ++i) {
    const Uuid uuid = Uuid::Random();
    EXPECT_EQ(uuid.bytes()[6] >> 4, 4);
    EXPECT_EQ(uuid.bytes()[8] >> 6, 2);
    EXPECT_TRUE(seen.insert(uuid).second);
  }
}

using ThingId = StrongId<struct ThingIdTag>;
using OtherId = StrongId<struct OtherIdTag>;
static_assert(!std::is_convertible_v<ThingId, OtherId>);
static_assert(!std::is_constructible_v<ThingId, OtherId>);

TEST(StrongIdTest, ParsesComparesAndHashes) {
  const StatusOr<ThingId> id = ThingId::Parse(kText);
  ASSERT_TRUE(id.ok());
  EXPECT_EQ(id->ToString(), kText);
  EXPECT_EQ(*id, ThingId(id->uuid()));
  EXPECT_LT(ThingId(), *id);
  EXPECT_EQ(std::hash<ThingId>()(*id), std::hash<ThingId>()(*id));
  EXPECT_FALSE(ThingId::Parse("x").ok());
  EXPECT_TRUE(ThingId().is_nil());
  EXPECT_NE(ThingId::Random(), ThingId::Random());
}

TEST(UuidTest, DerivesTheSameIdEverywhere) {
  const Uuid a = *Uuid::Parse("00000000-0000-4000-8000-00000000000a");
  const Uuid b = *Uuid::Parse("00000000-0000-4000-8000-00000000000b");
  // Scene files contain such IDs, so this value must never change.
  EXPECT_EQ(Uuid::Derive(a, b).ToString(),
            "5136fa41-72d0-864a-97ae-74a41d47845b");
  EXPECT_NE(Uuid::Derive(a, b), Uuid::Derive(b, a));
  EXPECT_NE(Uuid::Derive(a, a), Uuid::Derive(b, b));
}

TEST(UuidTest, DerivesDifferentIdsFromSimilarOnes) {
  std::set<Uuid> seen;
  for (uint8_t space = 0; space < 100; ++space) {
    for (uint8_t high = 0; high < 10; ++high) {
      for (uint8_t low = 0; low < 100; ++low) {
        std::array<uint8_t, 16> name = {};
        name[0] = high;
        name[15] = low;
        seen.insert(
            Uuid::Derive(Uuid(std::array<uint8_t, 16>{space}), Uuid(name)));
      }
    }
  }
  EXPECT_EQ(seen.size(), 100 * 10 * 100);
}

}  // namespace
}  // namespace moengine
