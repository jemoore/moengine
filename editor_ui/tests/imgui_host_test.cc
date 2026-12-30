#include "imgui_host.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "moengine/core/log.h"
#include "moengine/renderer/renderer.h"
#include "test_gpu.h"

namespace moengine {
namespace {

using ImagePointer = std::shared_ptr<const CanvasImage>;

class ImGuiHostTest : public testing::Test {
 protected:
  // Runs a frame with one window that fills everything. `content` returns
  // nothing.
  template <typename Function>
  Canvas Frame(const Function& content, float scale = 1) {
    host_.BeginFrame(kSize, scale, 1 / 60.f);
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(kSize.x, kSize.y));
    ImGui::Begin("Test", nullptr, ImGuiWindowFlags_NoDecoration);
    content();
    ImGui::End();
    return host_.EndFrame();
  }

  void Press(Button button) {
    host_.Handle(ButtonEvent{.button = button, .down = true});
    host_.Handle(ButtonEvent{.button = button, .down = false});
  }
  void Hold(Button button, bool down = true) {
    host_.Handle(ButtonEvent{.button = button, .down = down});
  }
  void Type(std::u32string_view text) {
    for (const char32_t character : text) host_.Handle(TextEvent{character});
  }
  // Copy and paste use Cmd on a Mac.
  static Button CommandKey() {
#ifdef __APPLE__
    return Button::kLeftSuper;
#else
    return Button::kRightControl;
#endif
  }

  static constexpr Vec2 kSize = {320, 240};
  std::string clipboard_ = "from outside";
  ImGuiHost host_{
      {.get = [this] { return clipboard_; },
       .set = [this](const std::string& text) { clipboard_ = text; }}};
};

TEST_F(ImGuiHostTest, ReturnsWhatToDraw) {
  const Canvas canvas = Frame([] { ImGui::TextUnformatted("Hello"); });
  EXPECT_EQ(canvas.size, kSize);
  ASSERT_FALSE(canvas.draws.empty());
  for (const CanvasDraw& draw : canvas.draws) {
    ASSERT_TRUE(std::holds_alternative<ImagePointer>(draw.source));
    const ImagePointer& image = std::get<ImagePointer>(draw.source);
    ASSERT_NE(image, nullptr);
    EXPECT_EQ(image->pixels.size(), size_t{image->width} * image->height);
    EXPECT_LE(draw.first_index + draw.index_count, canvas.indices.size());
    EXPECT_GE(draw.clip_min.x, 0);
    EXPECT_LE(draw.clip_max.x, kSize.x);
  }
  for (const uint32_t index : canvas.indices) {
    ASSERT_LT(index, canvas.vertices.size());
  }
}

TEST_F(ImGuiHostTest, KeepsTheImageOfLettersWhileItIsTheSame) {
  const auto letters = [](const Canvas& canvas) {
    return std::get<ImagePointer>(canvas.draws.at(0).source);
  };
  const auto show = [&](const char* text) {
    return letters(Frame([&] { ImGui::TextUnformatted(text); }));
  };
  show("abc");
  const ImagePointer before = show("abc");
  EXPECT_EQ(show("cab"), before);
  // Letters that were not seen before need a new image, and the old one is not
  // changed.
  const std::vector<uint32_t> old = before->pixels;
  const ImagePointer after = show("xyz\u00e4");
  EXPECT_NE(after, before);
  EXPECT_NE(after->pixels, old);
  EXPECT_EQ(before->pixels, old);
}

TEST_F(ImGuiHostTest, ShowsTexturesAndViews) {
  const AssetId asset = AssetId::Random();
  const auto image = std::make_shared<const CanvasImage>(
      CanvasImage{.width = 1, .height = 1, .pixels = {0xffffffff}});
  const Canvas canvas = Frame([&] {
    ImGui::Image(host_.Texture(asset), ImVec2(10, 10));
    ImGui::Image(host_.View({.scene = {}, .width = 7, .height = 5}),
                 ImVec2(10, 10));
    ImGui::Image(host_.Texture(image), ImVec2(10, 10));
    ImGui::Image(host_.View({.scene = {}, .width = 8, .height = 6}),
                 ImVec2(10, 10));
  });
  ASSERT_EQ(canvas.views.size(), 2);
  EXPECT_EQ(canvas.views[0].width, 7);
  EXPECT_EQ(canvas.views[1].width, 8);
  std::vector<CanvasSource> sources;
  sources.reserve(canvas.draws.size());
  for (const CanvasDraw& draw : canvas.draws) sources.push_back(draw.source);
  EXPECT_THAT(sources,
              testing::IsSupersetOf(std::vector<CanvasSource>{
                  asset, CanvasViewIndex{0}, image, CanvasViewIndex{1}}));
  // They are gone in the next frame, and their numbers are free again.
  EXPECT_TRUE(Frame([&] {
                EXPECT_EQ(host_.Texture(asset).GetTexID(), 1);
              }).views.empty());
}

TEST_F(ImGuiHostTest, HandlesTheMouse) {
  int clicks = 0;
  bool is_right_down = false;
  float wheel = 0;
  const auto run = [&] {
    Frame([&] {
      ImGui::SetCursorPos(ImVec2(100, 50));
      if (ImGui::Button("Button", ImVec2(80, 30))) ++clicks;
      is_right_down = ImGui::IsMouseDown(ImGuiMouseButton_Right);
      wheel += ImGui::GetIO().MouseWheel;
    });
  };
  run();
  host_.Handle(MouseMoveEvent{.position = {120, 60}});
  run();
  Press(Button::kMouseLeft);
  for (int i = 0; i < 3; ++i) run();
  EXPECT_EQ(clicks, 1);

  Hold(Button::kMouseRight);
  host_.Handle(ScrollEvent{.delta = {0, 2}});
  for (int i = 0; i < 3; ++i) run();
  EXPECT_TRUE(is_right_down);
  EXPECT_EQ(wheel, 2);

  // Beside the button.
  host_.Handle(MouseMoveEvent{.position = {90, 60}});
  Press(Button::kMouseLeft);
  for (int i = 0; i < 4; ++i) run();
  EXPECT_EQ(clicks, 1);
}

TEST_F(ImGuiHostTest, EditsText) {
  std::array<char, 100> text = {};
  const auto run = [&] {
    for (int i = 0; i < 8; ++i) {
      Frame([&] {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputText("Text", text.data(), text.size());
      });
    }
  };
  EXPECT_FALSE(host_.wants_keyboard());
  run();
  EXPECT_TRUE(host_.wants_keyboard());
  Type(U"h\u00e4llo!");
  Press(Button::kBackspace);
  run();
  EXPECT_STREQ(text.data(), "h\xc3\xa4llo");

  const auto shortcut = [&](Button button) {
    Hold(CommandKey());
    Press(button);
    Hold(CommandKey(), false);
    run();
  };
  shortcut(Button::kA);
  shortcut(Button::kC);
  EXPECT_EQ(clipboard_, "h\xc3\xa4llo");
  clipboard_ = "pasted";
  shortcut(Button::kV);
  EXPECT_STREQ(text.data(), "pasted");
}

TEST_F(ImGuiHostTest, ReleasesKeysWhenTheFocusIsLost) {
  bool is_down = false;
  bool is_shift_down = false;
  const auto run = [&] {
    for (int i = 0; i < 3; ++i) {
      Frame([&] {
        is_down = ImGui::IsKeyDown(ImGuiKey_W);
        is_shift_down = ImGui::GetIO().KeyShift;
      });
    }
  };
  for (int i = 0; i < 2; ++i) {
    Hold(Button::kW);
    Hold(Button::kRightShift);
    run();
    EXPECT_TRUE(is_down);
    EXPECT_TRUE(is_shift_down);
    host_.Handle(FocusLostEvent());
    run();
    EXPECT_FALSE(is_down);
    EXPECT_FALSE(is_shift_down);
  }
  Hold(Button::kLeftShift);
  run();
  EXPECT_TRUE(is_shift_down);
  Hold(Button::kLeftShift, false);
  run();
  EXPECT_FALSE(is_shift_down);
}

TEST_F(ImGuiHostTest, KnowsEveryKey) {
  // Each key arrives as one of its own, and other buttons do not.
  std::vector<int> keys;
  for (size_t i = 0; i < kButtonCount; ++i) {
    const auto button = static_cast<Button>(i);
    if (button >= Button::kMouseLeft && button <= Button::kMouse5) continue;
    Hold(button);
    std::vector<int> down;
    const auto run = [&] {
      for (int frame = 0; frame < 2; ++frame) {
        down.clear();
        Frame([&] {
          for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END;
               ++key) {
            const auto named = static_cast<ImGuiKey>(key);
            const std::string_view name = ImGui::GetKeyName(named);
            if (name.starts_with("Mod")) continue;
            if (ImGui::IsKeyDown(named)) down.push_back(key);
          }
        });
      }
    };
    run();
    EXPECT_EQ(down.size(), button < Button::kMouseLeft ? 1 : 0)
        << ButtonName(button);
    keys.insert(keys.end(), down.begin(), down.end());
    Hold(button, false);
    run();
    EXPECT_TRUE(down.empty()) << ButtonName(button);
  }
  std::ranges::sort(keys);
  EXPECT_EQ(std::ranges::adjacent_find(keys), keys.end());
}

TEST_F(ImGuiHostTest, ScalesEverything) {
  ImVec2 size;
  const auto measure = [&] {
    size = ImGui::CalcTextSize("Some words");
    size.y = ImGui::GetStyle().WindowPadding.y;
  };
  Frame(measure, 1);
  const ImVec2 normal = size;
  Frame(measure, 2);
  EXPECT_NEAR(size.x, 2 * normal.x, normal.x * 0.1f);
  EXPECT_EQ(size.y, 2 * normal.y);
  Frame(measure, 1);
  EXPECT_EQ(size.x, normal.x);
  EXPECT_EQ(size.y, normal.y);
  // Displays that report nonsense.
  for (const float scale : {0.0f, -1.0f, std::nanf(""), 1e9f}) {
    Frame(measure, scale);
    EXPECT_GT(size.x, 0);
  }
}

TEST_F(ImGuiHostTest, SurvivesStrangeSizesAndTimes) {
  for (const Vec2& size : {Vec2(0), Vec2(-5, 3)}) {
    host_.BeginFrame(size, 1, 0);
    ImGui::TextUnformatted("x");
    host_.EndFrame();
  }
  host_.BeginFrame(kSize, 1, std::nanf(""));
  host_.EndFrame();
}

TEST_F(ImGuiHostTest, TellsTheShapeOfThePointer) {
  std::array<char, 10> text = {};
  const auto run = [&] {
    for (int i = 0; i < 2; ++i) {
      Frame([&] {
        ImGui::SetCursorPos(ImVec2(0, 0));
        ImGui::InputText("##text", text.data(), text.size());
      });
    }
  };
  host_.Handle(MouseMoveEvent{.position = {200, 200}});
  run();
  EXPECT_EQ(host_.cursor(), CursorShape::kArrow);
  host_.Handle(MouseMoveEvent{.position = {20, 8}});
  run();
  EXPECT_EQ(host_.cursor(), CursorShape::kText);
}

TEST_F(ImGuiHostTest, SeveralCanExist) {
  ImGuiHost other;
  host_.Handle(MouseMoveEvent{.position = {5, 6}});
  other.Handle(MouseMoveEvent{.position = {7, 8}});
  ImVec2 position;
  Frame([&] { position = ImGui::GetMousePos(); });
  EXPECT_EQ(position.x, 5);
  other.BeginFrame(kSize, 1, 0.1f);
  EXPECT_EQ(ImGui::GetMousePos().x, 7);
  other.EndFrame();
}

TEST_F(ImGuiHostTest, IsVisible) {
  Logger logger;
  auto renderer = CreateTestRenderer(
      {.logger = &logger,
       .load_asset = [](const AssetId&) -> StatusOr<std::string> {
         return Status(StatusCode::kNotFound, "there are no assets");
       },
       .enable_validation = true});
  MO_SKIP_WITHOUT_GPU(renderer.status());
  Canvas canvas;
  for (int i = 0; i < 2; ++i) {
    canvas = Frame([] {
      ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(200, 100),
                                                ImVec2(240, 140), 0xff0000ff);
      ImGui::SetCursorPos(ImVec2(10, 10));
      ImGui::TextUnformatted("MMMM");
      // Windows have vertices of their own.
      ImGui::SetNextWindowPos(ImVec2(20, 150));
      ImGui::SetNextWindowSize(ImVec2(50, 50));
      ImGui::PushStyleColor(ImGuiCol_WindowBg, 0xff00ff00);
      ImGui::Begin("Second", nullptr, ImGuiWindowFlags_NoDecoration);
      ImGui::End();
      ImGui::PopStyleColor();
    });
  }
  const auto image = (*renderer)->RenderCanvasImage(canvas, 320, 240);
  ASSERT_EQ(image.status(), OkStatus());
  const auto at = [&](size_t x, size_t y) {
    return image->pixels[y * 320 + x];
  };
  EXPECT_EQ(at(220, 120)[0], 255);
  EXPECT_EQ(at(220, 120)[1], 0);
  EXPECT_LT(at(195, 120)[0], 50);
  EXPECT_EQ(at(45, 175)[1], 255);
  EXPECT_EQ(at(45, 175)[0], 0);
  // Letters are bright and have dark space in between.
  int bright = 0;
  int dark = 0;
  for (size_t y = 10; y < 25; ++y) {
    for (size_t x = 10; x < 50; ++x) {
      bright += at(x, y)[1] > 200 ? 1 : 0;
      dark += at(x, y)[1] < 50 ? 1 : 0;
    }
  }
  EXPECT_GT(bright, 30);
  EXPECT_GT(dark, 100);
  EXPECT_EQ((*renderer)->problem_count(), 0);
}

}  // namespace
}  // namespace moengine
