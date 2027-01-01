#include "moengine/ui/ui.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <limits>
#include <map>
#include <string>

#include "moengine/assets/original_file.h"
#include "moengine/core/log.h"
#include "moengine/ui/components.h"
#include "test_fonts.h"

namespace moengine {
namespace {

using testing::Each;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::SizeIs;

constexpr Vec2 kScreen(1920, 1080);

class UiTest : public testing::Test {
 protected:
  UiTest() {
    logger_.AddSink(log_);
    RegisterUiComponents(components_);
  }

  Ui::Options Options(uint32_t atlas_size = 2048) {
    return {.logger = &logger_,
            .load_asset = [this](const AssetId& id) -> StatusOr<std::string> {
              ++loads_;
              const auto it = files_.find(id);
              if (it != files_.end()) return it->second;
              return Status(StatusCode::kNotFound, "the font is missing");
            },
            .atlas_size = atlas_size};
  }
  template <typename Component>
  Entity Add(const Component& component) {
    const Entity entity = scene_.Create("element");
    scene_.Set(entity, component);
    return entity;
  }
  void ExpectBounds(Entity entity, const Vec2& min, const Vec2& max,
                    const Vec2& screen = kScreen) {
    const std::optional<UiRect> bounds = ui_.BoundsOf(scene_, entity, screen);
    ASSERT_TRUE(bounds.has_value());
    EXPECT_LT(glm::distance(bounds->min, min), 0.01f)
        << bounds->min.x << ", " << bounds->min.y;
    EXPECT_LT(glm::distance(bounds->max, max), 0.01f)
        << bounds->max.x << ", " << bounds->max.y;
  }

  Logger logger_;
  const std::shared_ptr<MemoryLogSink> log_ =
      std::make_shared<MemoryLogSink>(100);
  std::map<AssetId, std::string> files_;
  int loads_ = 0;
  ComponentRegistry components_;
  Scene scene_{components_};
  Ui ui_{Options()};
};

TEST_F(UiTest, AnchorsPlaceElements) {
  const auto add = [&](UiAnchor anchor, const Vec2& offset = Vec2(0)) {
    return Add(
        UiImage{.size = Vec2(200, 100), .anchor = anchor, .offset = offset});
  };
  ExpectBounds(add(UiAnchor::kTopLeft), {0, 0}, {200, 100});
  ExpectBounds(add(UiAnchor::kTop), {860, 0}, {1060, 100});
  ExpectBounds(add(UiAnchor::kTopRight), {1720, 0}, {1920, 100});
  ExpectBounds(add(UiAnchor::kLeft), {0, 490}, {200, 590});
  ExpectBounds(add(UiAnchor::kCenter), {860, 490}, {1060, 590});
  ExpectBounds(add(UiAnchor::kRight), {1720, 490}, {1920, 590});
  ExpectBounds(add(UiAnchor::kBottomLeft), {0, 980}, {200, 1080});
  ExpectBounds(add(UiAnchor::kBottom), {860, 980}, {1060, 1080});
  ExpectBounds(add(UiAnchor::kBottomRight), {1720, 980}, {1920, 1080});
  const Entity moved = add(UiAnchor::kBottomRight, {-20, -10});
  ExpectBounds(moved, {1700, 970}, {1900, 1070});
  // Twice as large on a screen that is twice as high, whatever its width is.
  ExpectBounds(moved, {1000 - 440, 2160 - 220}, {1000 - 40, 2160 - 20},
               {1000, 2160});
}

TEST_F(UiTest, DrawsInTheOrderOfTheHierarchy) {
  const Entity last = Add(UiImage{.color = {.r = 3}});
  const Entity first = Add(UiImage{.color = {.r = 1}});
  scene_.Set(first, UiText{.text = "i j", .color = {.r = 2}});
  ASSERT_EQ(scene_.SetParent(last, scene_.Create("end")), OkStatus());
  const UiFrame frame = ui_.Draw(scene_, kScreen);
  ASSERT_THAT(frame.quads, SizeIs(4));  // The space has none.
  EXPECT_EQ(frame.quads[0].color.r, 1);
  EXPECT_EQ(frame.quads[1].color.r, 2);
  EXPECT_TRUE(frame.quads[1].is_glyph);
  EXPECT_EQ(frame.quads[2].color.r, 2);
  EXPECT_EQ(frame.quads[3].color.r, 3);
  EXPECT_FALSE(frame.quads[3].is_glyph);
}

TEST_F(UiTest, TextLiesOnPixels) {
  const Entity text = Add(UiText{.text = "HI",
                                 .size = 33,
                                 .anchor = UiAnchor::kCenter,
                                 .offset = Vec2(0.3f, 0.7f)});
  const UiFrame frame = ui_.Draw(scene_, {1001, 777});
  ASSERT_THAT(frame.quads, SizeIs(2));
  const UiRect bounds = ui_.BoundsOf(scene_, text, {1001, 777}).value();
  for (const UiQuad& quad : frame.quads) {
    EXPECT_EQ(quad.rect.min, glm::round(quad.rect.min));
    EXPECT_EQ(quad.rect.max, glm::round(quad.rect.max));
    EXPECT_TRUE(bounds.Contains(quad.rect.min));
    EXPECT_TRUE(bounds.Contains(quad.rect.max));
    // One pixel of the atlas for each on the screen.
    const Vec2 texels = (quad.uv.max - quad.uv.min) * 2048.0f;
    EXPECT_LT(glm::distance(texels, quad.rect.max - quad.rect.min), 0.01f);
  }
}

TEST_F(UiTest, BoundsAreAroundTextAndImage) {
  const Entity entity = Add(UiImage{.size = Vec2(50)});
  scene_.Set(entity, UiText{.text = "x", .size = 100, .offset = Vec2(200, 0)});
  const UiRect bounds = ui_.BoundsOf(scene_, entity, kScreen).value();
  EXPECT_EQ(bounds.min, Vec2(0));
  EXPECT_GT(bounds.max.x, 230);
  EXPECT_GT(bounds.max.y, 100);
  EXPECT_FALSE(bounds.Contains(bounds.max));
  const Entity none = scene_.Create("none");
  EXPECT_FALSE(ui_.BoundsOf(scene_, none, kScreen).has_value());
  EXPECT_FALSE(ui_.BoundsOf(scene_, Add(UiText{}), kScreen).has_value());
  scene_.Destroy(none);
  EXPECT_FALSE(ui_.BoundsOf(scene_, none, kScreen).has_value());
}

TEST_F(UiTest, ElementsCanBeHidden) {
  const Entity entity = Add(UiImage{.size = Vec2(50), .visible = false});
  scene_.Set(entity, UiText{.text = "x", .visible = false});
  EXPECT_TRUE(ui_.Draw(scene_, kScreen).quads.empty());
  // So that hidden buttons cannot be clicked.
  EXPECT_FALSE(ui_.BoundsOf(scene_, entity, kScreen).has_value());
}

TEST_F(UiTest, UsesOtherFonts) {
  const AssetRef bold{.id = AssetId::Random(), .path = "bold.ttf"};
  files_[bold.id] = EncodeOriginalFile(AssetType::kFont, ReadRoboto("Bold"));
  const Entity normal = Add(UiText{.text = "mmm"});
  const Entity other = Add(UiText{.text = "mmm", .font = bold});
  const auto width = [&](Entity entity) {
    return ui_.BoundsOf(scene_, entity, kScreen)->max.x;
  };
  const float bold_width = width(other);
  EXPECT_NE(bold_width, width(normal));
  EXPECT_THAT(ui_.Draw(scene_, kScreen).quads, SizeIs(6));
  EXPECT_EQ(loads_, 1);
  // The file has changed.
  files_[bold.id] = EncodeOriginalFile(AssetType::kFont, ReadRoboto("Regular"));
  ui_.ForgetFont(bold.id);
  EXPECT_EQ(width(other), width(normal));
  EXPECT_THAT(ui_.Draw(scene_, kScreen).quads, SizeIs(6));
  // Its letters are gone, since the next font may get the same address.
  scene_.Destroy(other);
  scene_.Destroy(normal);
  ui_.ForgetFont(bold.id);
  EXPECT_THAT(ui_.Draw(scene_, kScreen).atlas->pixels, Each(0));
}

TEST_F(UiTest, WrongFontsAreReportedOnce) {
  const AssetRef missing{.id = AssetId::Random(), .path = "gone.ttf"};
  Add(UiText{.text = "a", .font = missing});
  EXPECT_THAT(ui_.Draw(scene_, kScreen).quads, SizeIs(1));
  EXPECT_THAT(ui_.Draw(scene_, kScreen).quads, SizeIs(1));
  ASSERT_THAT(log_->Entries(), SizeIs(1));
  EXPECT_THAT(log_->Entries()[0].message, HasSubstr("missing"));
}

TEST_F(UiTest, OldLettersMakeRoom) {
  Ui small(Options(128));
  const Entity text = Add(UiText{.text = "", .size = 64});
  // All of them together would not fit.
  for (const std::string letters : {"abcde", "fghij", "klmno", "pqrst"}) {
    scene_.Edit<UiText>(text, [&](UiText& it) { it.text = letters; });
    EXPECT_THAT(small.Draw(scene_, kScreen).quads, SizeIs(5));
  }
  EXPECT_THAT(log_->Entries(), IsEmpty());
  scene_.Edit<UiText>(text,
                      [](UiText& it) { it.text = "abcdefghijklmnopqrstuvw"; });
  EXPECT_LT(small.Draw(scene_, kScreen).quads.size(), 23);
  small.Draw(scene_, kScreen);
  ASSERT_THAT(log_->Entries(), SizeIs(1));
  EXPECT_THAT(log_->Entries()[0].message, HasSubstr("no room"));
}

TEST_F(UiTest, WrongNumbersDoNoHarm) {
  constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
  constexpr float kInfinity = std::numeric_limits<float>::infinity();
  for (const float wrong : {kNan, kInfinity, -kInfinity, -5.0f, 0.0f, 1e30f}) {
    Add(UiText{.text = "a", .size = wrong});
    Add(UiText{.text = "a", .offset = Vec2(wrong)});
    Add(UiImage{.size = Vec2(wrong)});
    Add(UiImage{.offset = Vec2(wrong)});
    ui_.Draw(scene_, kScreen);
    EXPECT_THAT(ui_.Draw(scene_, {wrong, 100}).quads.empty(), wrong != 1e30f);
  }
}

}  // namespace
}  // namespace moengine
