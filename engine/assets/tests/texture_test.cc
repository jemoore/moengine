#include "moengine/assets/texture.h"

#include <gtest/gtest.h>

#include <string>

#include "moengine/assets/binary.h"
#include "moengine/assets/cooked_file.h"

namespace moengine {
namespace {

Texture MakeTexture() {
  return {
      .format = TextureFormat::kRgba8,
      .width = 5,
      .height = 2,
      .mips = {std::string(40, 'a'), std::string(8, 'b'), std::string(4, 'c')}};
}

TEST(TextureTest, KnowsTheLevels) {
  EXPECT_EQ(FullMipCount(1, 1), 1);
  EXPECT_EQ(FullMipCount(5, 2), 3);
  EXPECT_EQ(FullMipCount(256, 1), 9);
  EXPECT_EQ(MipSize(5, 1), 2);
  EXPECT_EQ(MipSize(5, 2), 1);
  EXPECT_EQ(MipSize(5, 40), 1);
}

TEST(TextureTest, SurvivesSaving) {
  Texture texture = MakeTexture();
  auto decoded = DecodeTexture(EncodeTexture(texture));
  ASSERT_EQ(decoded.status(), OkStatus());
  EXPECT_EQ(decoded->format, texture.format);
  EXPECT_EQ(decoded->width, 5);
  EXPECT_EQ(decoded->height, 2);
  EXPECT_EQ(decoded->mips, texture.mips);

  texture.mips.resize(1);
  decoded = DecodeTexture(EncodeTexture(texture));
  ASSERT_EQ(decoded.status(), OkStatus());
  EXPECT_EQ(decoded->mips, texture.mips);
}

// With a correct checksum, as from a faulty importer.
TEST(TextureTest, RefusesInvalidContent) {
  const auto decode = [](uint32_t format, uint32_t width, uint32_t height,
                         uint32_t mips, size_t bytes) {
    BinaryWriter writer;
    writer.U32(format);
    writer.U32(width);
    writer.U32(height);
    writer.U32(mips);
    writer.Bytes(std::string(bytes, 'x'));
    return DecodeTexture(
               EncodeCookedFile(AssetType::kTexture, 1, writer.data()))
        .status()
        .code();
  };
  EXPECT_EQ(decode(1, 2, 1, 2, 12), StatusCode::kOk);
  EXPECT_EQ(decode(0, 2, 1, 2, 12), StatusCode::kDataLoss);
  EXPECT_EQ(decode(1, 0, 1, 1, 0), StatusCode::kDataLoss);
  EXPECT_EQ(decode(1, 2, 0, 1, 0), StatusCode::kDataLoss);
  EXPECT_EQ(decode(1, 16385, 1, 1, 65540), StatusCode::kDataLoss);
  EXPECT_EQ(decode(1, 2, 1, 0, 0), StatusCode::kDataLoss);
  EXPECT_EQ(decode(1, 2, 1, 3, 16), StatusCode::kDataLoss);
  EXPECT_EQ(decode(1, 2, 1, 2, 11), StatusCode::kDataLoss);
  EXPECT_EQ(decode(1, 2, 1, 2, 13), StatusCode::kDataLoss);
  EXPECT_EQ(DecodeTexture("").status().code(), StatusCode::kDataLoss);
}

TEST(TextureDeathTest, RefusesToWriteInvalidTextures) {
  Texture texture = MakeTexture();
  texture.mips[1].pop_back();
  EXPECT_DEATH(EncodeTexture(texture), "wrong size");
  texture.mips.pop_back();
  EXPECT_DEATH(EncodeTexture(texture), "invalid texture");
}

}  // namespace
}  // namespace moengine
