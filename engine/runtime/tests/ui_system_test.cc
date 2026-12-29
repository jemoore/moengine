#include "moengine/runtime/ui_system.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <map>
#include <memory>
#include <string>
#include <utility>

#include "image.h"
#include "moengine/assets/texture.h"
#include "moengine/core/log.h"
#include "moengine/renderer/components.h"
#include "moengine/renderer/renderer.h"
#include "moengine/runtime/engine.h"
#include "moengine/runtime/render_system.h"
#include "moengine/ui/components.h"
#include "test_gpu.h"

namespace moengine {
namespace {

using testing::SizeIs;

class UiSystemTest : public testing::Test {
 protected:
  UiSystemTest() {
    RegisterRendererComponents(components_);
    RegisterUiComponents(components_);
    auto ui = std::make_unique<UiSystem>(
        UiSystem::Options{.ui = {.logger = &logger_, .load_asset = load_},
                          .screen_size = [this] { return screen_; }});
    ui_ = ui.get();
    engine_.AddSystem(std::move(ui));
    engine_.AddSystem(std::make_unique<RenderSystem>(
        [this](const RenderScene& scene) {
          drawn_ = scene;
          return OkStatus();
        },
        nullptr, ui_));
  }

  Entity AddText(const UiText& text) {
    const Entity entity = engine_.scene().Create("text");
    engine_.scene().Set(entity, text);
    return entity;
  }
  Entity AddImage(const UiImage& image) {
    const Entity entity = engine_.scene().Create("image");
    engine_.scene().Set(entity, image);
    return entity;
  }

  std::map<AssetId, std::string> files_;
  const Ui::AssetLoader load_ =
      [this](const AssetId& id) -> StatusOr<std::string> {
    const auto it = files_.find(id);
    if (it != files_.end()) return it->second;
    return Status(StatusCode::kNotFound, "no such asset");
  };
  ComponentRegistry components_;
  Logger logger_;
  Engine engine_{components_, logger_};
  Vec2 screen_ = Vec2(960, 540);
  UiSystem* ui_ = nullptr;
  RenderScene drawn_;
};

TEST_F(UiSystemTest, ElementsReachTheRenderer) {
  const AssetRef texture{.id = AssetId::Random()};
  AddImage({.texture = texture,
            .color = {.r = 0.1f, .g = 0.2f, .b = 0.3f, .a = 0.4f},
            .offset = Vec2(20, 40)});
  AddText({.text = "a"});
  ASSERT_EQ(engine_.Step(1), OkStatus());
  EXPECT_EQ(drawn_.overlay.size, screen_);
  ASSERT_THAT(drawn_.overlay.quads, SizeIs(2));
  const OverlayQuad& image = drawn_.overlay.quads[0];
  EXPECT_EQ(image.min, Vec2(10, 20));
  EXPECT_EQ(image.max, Vec2(60, 70));
  EXPECT_EQ(image.uv_min, Vec2(0));
  EXPECT_EQ(image.uv_max, Vec2(1));
  EXPECT_EQ(image.texture, texture.id);
  EXPECT_EQ(image.color.b, 0.3f);
  EXPECT_FALSE(image.is_glyph);
  EXPECT_TRUE(drawn_.overlay.quads[1].is_glyph);

  // Uploading the letters takes time, so only do it if there are new ones.
  const auto atlas = drawn_.overlay.atlas;
  ASSERT_EQ(engine_.Step(1), OkStatus());
  EXPECT_EQ(drawn_.overlay.atlas, atlas);
  AddText({.text = "b"});
  ASSERT_EQ(engine_.Step(1), OkStatus());
  EXPECT_NE(drawn_.overlay.atlas, atlas);
}

TEST_F(UiSystemTest, FindsWhatIsAtAPoint) {
  const Entity image = AddImage({.anchor = UiAnchor::kBottomRight});
  EXPECT_TRUE(ui_->IsAt(engine_.scene(), image, {910, 490}));
  EXPECT_TRUE(ui_->IsAt(engine_.scene(), image, {959, 539}));
  EXPECT_FALSE(ui_->IsAt(engine_.scene(), image, {909, 500}));
  EXPECT_FALSE(ui_->IsAt(engine_.scene(), image, {960, 500}));
  const Entity none = engine_.scene().Create("none");
  EXPECT_FALSE(ui_->IsAt(engine_.scene(), none, {0, 0}));
  // A window that is minimized has no size.
  screen_ = Vec2(0);
  EXPECT_EQ(ui_->ScreenSize(), Vec2(1920, 1080));
}

TEST_F(UiSystemTest, MatchesGolden) {
  StatusOr<std::unique_ptr<Renderer>> renderer = CreateTestRenderer(
      {.logger = &logger_, .load_asset = load_, .enable_validation = true});
  MO_SKIP_WITHOUT_GPU(renderer.status());

  // Red and green over blue and white.
  const AssetRef texture{.id = AssetId::Random()};
  files_[texture.id] = EncodeTexture(
      {.format = TextureFormat::kRgba8,
       .width = 2,
       .height = 2,
       .mips = {{'\xff', '\0', '\0', '\xff', '\0', '\xff', '\0', '\xff', '\0',
                 '\0', '\xff', '\xff', '\xff', '\xff', '\xff', '\xff'}}});
  screen_ = Vec2(512);
  AddImage({.color = {.r = 0.02f, .g = 0.05f, .b = 0.1f}, .size = Vec2(1080)});
  AddImage({.texture = texture,
            .size = Vec2(200),
            .anchor = UiAnchor::kBottomRight,
            .offset = Vec2(-40, -40)});
  AddText({.text = "Score: 1,250",
           .size = 90,
           .color = {.r = 1, .g = 0.7f, .b = 0.1f},
           .offset = Vec2(40, 20)});
  AddText({.text = "Gr\xc3\xbc\xc3\x9f"
                   "e, AVATAR\nsecond line\n3rd",
           .size = 80,
           .anchor = UiAnchor::kCenter,
           .align = UiAlign::kCenter});
  AddText({.text = "half\ntransparent",
           .size = 60,
           .color = {.a = 0.5f},
           .anchor = UiAnchor::kBottomLeft,
           .offset = Vec2(40, -40)});
  AddText({.text = "small text, 24 pixels at 1080",
           .size = 24,
           .anchor = UiAnchor::kRight,
           .offset = Vec2(-10, 200),
           .align = UiAlign::kRight});
  ASSERT_EQ(engine_.Step(1), OkStatus());
  // There is no camera, so this is all there is.
  drawn_.camera = RenderCamera();
  drawn_.environment.sky_visible = false;
  StatusOr<RenderedImage> image = (*renderer)->RenderImage(drawn_, 512, 512);
  ASSERT_EQ(image.status(), OkStatus());
  ExpectMatchesGolden(
      {.width = 512, .height = 512, .pixels = std::move(image->pixels)}, "ui");
  EXPECT_EQ((*renderer)->problem_count(), 0);
}

}  // namespace
}  // namespace moengine
