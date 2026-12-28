#include "moengine/assets/cooked_file.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <string>

namespace moengine {
namespace {

using testing::HasSubstr;

TEST(CookedFileTest, ReturnsThePayload) {
  for (const std::string& payload : {std::string(), std::string("a\0b", 3)}) {
    const std::string file = EncodeCookedFile(AssetType::kMesh, 3, payload);
    const auto decoded = DecodeCookedFile(file, AssetType::kMesh, 3);
    ASSERT_EQ(decoded.status(), OkStatus());
    EXPECT_EQ(*decoded, payload);
  }
}

TEST(CookedFileTest, NoticesEveryDamagedBit) {
  std::string file = EncodeCookedFile(AssetType::kTexture, 1, "some pixels");
  for (size_t i = 0; i < file.size() * 8; ++i) {
    const char original = file[i / 8];
    file[i / 8] = static_cast<char>(original ^ (1 << (i % 8)));
    EXPECT_EQ(DecodeCookedFile(file, AssetType::kTexture, 1).status().code(),
              StatusCode::kDataLoss)
        << "bit " << i;
    file[i / 8] = original;
  }
}

TEST(CookedFileTest, NoticesAWrongLength) {
  const std::string file = EncodeCookedFile(AssetType::kFont, 1, "letters");
  for (size_t length = 0; length < file.size(); ++length) {
    EXPECT_EQ(DecodeCookedFile(file.substr(0, length), AssetType::kFont, 1)
                  .status()
                  .code(),
              StatusCode::kDataLoss)
        << length;
  }
  EXPECT_EQ(DecodeCookedFile(file + "x", AssetType::kFont, 1).status().code(),
            StatusCode::kDataLoss);
}

TEST(CookedFileTest, TellsAnotherTypeOrVersionFromDamage) {
  const std::string file = EncodeCookedFile(AssetType::kMesh, 2, "x");
  const Status type = DecodeCookedFile(file, AssetType::kScript, 2).status();
  EXPECT_EQ(type.code(), StatusCode::kFailedPrecondition);
  EXPECT_THAT(type.message(), HasSubstr("expected a script of version 2, but "
                                        "found a mesh of version 2"));
  EXPECT_EQ(DecodeCookedFile(file, AssetType::kMesh, 1).status().code(),
            StatusCode::kFailedPrecondition);
}

TEST(CookedFileTest, NamesEveryType) {
  for (uint32_t i = 1; i <= 9; ++i) {
    EXPECT_NE(AssetTypeName(static_cast<AssetType>(i)), "unknown") << i;
  }
  EXPECT_EQ(AssetTypeName(static_cast<AssetType>(0)), "unknown");
}

}  // namespace
}  // namespace moengine
