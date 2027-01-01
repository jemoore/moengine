// Uses the UI like a person: with the mouse and the keyboard.

#ifndef MOENGINE_EDITOR_UI_TESTS_UI_TEST_H_
#define MOENGINE_EDITOR_UI_TESTS_UI_TEST_H_

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "editor_ui_parts.h"
#include "moengine/core/job_system.h"
#include "moengine/core/log.h"
#include "moengine/editor_ui/editor_ui.h"
#include "moengine/scene/components.h"
#include "temp_dir.h"

namespace moengine {

class EditorUiTest : public testing::Test {
 protected:
  void SetUp() override {
    const std::u8string path = (directory_.path() / "game").generic_u8string();
    Run("project.create", {{"directory", std::string(path.begin(), path.end())},
                           {"name", "Test"}});
    // Start with nothing.
    Json ids = Json::array();
    const Scene& scene = editor_.session()->scene();
    for (const Entity root : scene.Roots()) {
      ids.push_back(scene.Id(root).ToString());
    }
    for (const Json& id : ids) Run("entity.delete", {{"entity", id}});
    ui_.parts().host.RecordItems(true);
    Frames(4);
  }

  Json Run(std::string_view command, const Json& parameters) {
    const StatusOr<Json> result = editor_.Run(command, parameters, "test");
    EXPECT_EQ(result.status(), OkStatus()) << command << " " << parameters;
    return result.ok() ? *result : Json::object();
  }
  EntityId Create(const std::string& name, const EntityId& parent = {}) {
    Json parameters = {{"name", name}};
    if (!parent.is_nil()) parameters["parent"] = parent.ToString();
    const Json result = Run("entity.create", parameters);
    return *EntityId::Parse(result["entity"].get<std::string>());
  }

  void Frames(int count = 1) {
    for (int i = 0; i < count; ++i) {
      editor_.Update(std::chrono::milliseconds(20));
      canvas_ = ui_.Draw({.size = {1280, 800}, .scale = 1, .seconds = 0.02f});
    }
  }
  const ImGuiHost::Item* Find(std::string_view label) {
    const auto& items = ui_.parts().host.items();
    const auto it = std::ranges::find(items, label, &ImGuiHost::Item::label);
    return it == items.end() ? nullptr : &*it;
  }
  bool IsShown(std::string_view label) { return Find(label) != nullptr; }
  Vec2 MiddleOf(std::string_view label) {
    const ImGuiHost::Item* const item = Find(label);
    EXPECT_TRUE(item) << label;
    return item ? (item->min + item->max) * 0.5f : Vec2(0);
  }

  void MoveTo(const Vec2& position) {
    ui_.Handle(MouseMoveEvent{.position = position});
    Frames(2);
  }
  void Hold(Button button, bool down = true) {
    ui_.Handle(ButtonEvent{.button = button, .down = down});
    Frames(2);
  }
  void Press(Button button) {
    Hold(button);
    Hold(button, false);
  }
  // Or both would become a double click.
  void WaitForNextClick() { Frames(20); }
  void ClickAt(const Vec2& position, Button button = Button::kMouseLeft) {
    MoveTo(position);
    Press(button);
    WaitForNextClick();
  }
  void Click(std::string_view label, Button button = Button::kMouseLeft) {
    ClickAt(MiddleOf(label), button);
  }
  void Drag(const Vec2& from, const Vec2& to) {
    MoveTo(from);
    Hold(Button::kMouseLeft);
    for (int i = 1; i <= 5; ++i) {
      MoveTo(from + (to - from) * (static_cast<float>(i) / 5));
    }
    Hold(Button::kMouseLeft, false);
    WaitForNextClick();
  }
  void Type(std::u32string_view text) {
    for (const char32_t character : text) ui_.Handle(TextEvent{character});
    Frames(8);
  }
  static Button CommandKey() {
#ifdef __APPLE__
    return Button::kLeftSuper;
#else
    return Button::kLeftControl;
#endif
  }

  const Scene& scene() { return editor_.session()->scene(); }
  Entity At(const EntityId& id) { return *scene().FindById(id); }
  size_t Steps() { return editor_.session()->undo_steps().size(); }
  std::vector<std::string> Names() {
    std::vector<std::string> names;
    for (const Entity entity : scene().InOrder()) {
      names.push_back(scene().TryGet<Name>(entity)->name);
    }
    return names;
  }

  // What the 3D view uses. By default nothing is ever found.
  ViewportPanel::FindObject find_object_;
  TempDir directory_;
  LogHistory log_{100};
  Logger logger_;
  JobSystem jobs_{1};
  Editor editor_{{.logger = &logger_,
                  .log = &log_,
                  .jobs = &jobs_,
                  .create_renderer = {},
                  .interactive = true,
                  .templates = MOENGINE_TEMPLATES_DIRECTORY}};
  EditorUi ui_{
      {.editor = &editor_,
       .log = &log_,
       .run =
           [this](std::string_view command, const Json& parameters) {
             return editor_.Run(command, parameters, "person");
           },
       .find_object =
           [this](const RenderScene& scene, uint32_t width, uint32_t height,
                  uint32_t x, uint32_t y) {
             return find_object_ ? find_object_(scene, width, height, x, y)
                                 : std::optional<size_t>();
           },
       .send_input =
           [this](const InputEvent& event) { editor_.SendInput(event); },
       .get_clipboard = {},
       .set_clipboard = {}}};
  Canvas canvas_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_TESTS_UI_TEST_H_
