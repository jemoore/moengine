#include "moengine/assets/material.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <limits>
#include <string>

#include "moengine/assets/cooked_file.h"

namespace moengine {
namespace {

using testing::HasSubstr;

class MaterialTest : public testing::Test {
 protected:
  MaterialTest() { RegisterMaterialTypes(types_); }
  TypeRegistry types_;
};

TEST_F(MaterialTest, SurvivesSaving) {
  Material material;
  material.base_color = {0.1f, 0.2f, 0.3f, 0.4f};
  material.metallic = 0.5f;
  material.normal_texture = {.texture = {.id = AssetId::Random()},
                             .uv_set = 1,
                             .scale = {2, 3},
                             .wrap_v = TextureWrap::kClamp};
  material.emissive = {1, 0.5f, 0};
  material.alpha_mode = AlphaMode::kMask;
  material.unlit = true;
  const auto file = EncodeMaterial(types_, material);
  ASSERT_EQ(file.status(), OkStatus());
  const auto decoded = DecodeMaterial(types_, *file);
  ASSERT_EQ(decoded.status(), OkStatus());
  EXPECT_EQ(decoded->base_color, material.base_color);
  EXPECT_EQ(decoded->metallic, 0.5f);
  EXPECT_EQ(decoded->roughness, 1);
  EXPECT_EQ(decoded->normal_texture.texture, material.normal_texture.texture);
  EXPECT_EQ(decoded->normal_texture.uv_set, 1);
  EXPECT_EQ(decoded->normal_texture.scale, Vec2(2, 3));
  EXPECT_EQ(decoded->normal_texture.wrap_u, TextureWrap::kRepeat);
  EXPECT_EQ(decoded->normal_texture.wrap_v, TextureWrap::kClamp);
  EXPECT_TRUE(decoded->base_color_texture.texture.id.is_nil());
  EXPECT_EQ(decoded->emissive, material.emissive);
  EXPECT_EQ(decoded->alpha_mode, AlphaMode::kMask);
  EXPECT_TRUE(decoded->unlit);
  EXPECT_FALSE(decoded->double_sided);
}

TEST_F(MaterialTest, RefusesInvalidValues) {
  Material material;
  material.metallic = std::numeric_limits<float>::quiet_NaN();
  EXPECT_FALSE(EncodeMaterial(types_, material).ok());
  const std::string file =
      EncodeCookedFile(AssetType::kMaterial, 1, R"({"metallic":2})");
  EXPECT_THAT(DecodeMaterial(types_, file).status().message(),
              HasSubstr("metallic"));
  EXPECT_EQ(DecodeMaterial(types_, "").status().code(), StatusCode::kDataLoss);
}

}  // namespace
}  // namespace moengine
