// Dear ImGui without a window or a GPU: gets input events and returns what to
// draw as a Canvas.

#ifndef MOENGINE_EDITOR_UI_SRC_IMGUI_HOST_H_
#define MOENGINE_EDITOR_UI_SRC_IMGUI_HOST_H_

#include <imgui.h>

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/platform/input_types.h"
#include "moengine/platform/window.h"
#include "moengine/renderer/canvas.h"

namespace moengine {

// ImGui keeps its current context in a global variable. BeginFrame sets it, so
// several hosts can exist, but the frames of two must not overlap. Main thread
// only.
class ImGuiHost {
 public:
  // Both may be empty, and then copied text only exists in this host.
  struct Clipboard {
    std::function<std::string()> get;
    std::function<void(const std::string&)> set;
  };

  // A widget or a window that was shown.
  struct Item {
    unsigned int id = 0;
    std::string label;  // Empty for some.
    Vec2 min = Vec2(0);
    Vec2 max = Vec2(0);
  };

  explicit ImGuiHost(Clipboard clipboard = {});
  ~ImGuiHost();
  ImGuiHost(const ImGuiHost&) = delete;
  ImGuiHost& operator=(const ImGuiHost&) = delete;

  // Positions are in the pixels that BeginFrame gets the size in.
  void Handle(const InputEvent& event);

  // From here to EndFrame, functions of ImGui can be called. `size` is in
  // pixels, `scale` enlarges text and everything around it, and `seconds` is
  // the time since the last frame.
  void BeginFrame(const Vec2& size, float scale, float seconds);
  // The canvas has everything that was drawn since BeginFrame.
  Canvas EndFrame();

  // For ImGui::Image, until EndFrame.
  ImTextureRef Texture(CanvasSource source);
  // Shows a scene as a texture.
  ImTextureRef View(CanvasView view);

  // Remembers where everything is, so that tests can click on it by name.
  void RecordItems(bool enabled);
  // Of the last frame, in the order in which they were drawn.
  const std::vector<Item>& items() const { return items_; }

  // What the pointer should look like, as of the last frame.
  CursorShape cursor() const { return cursor_; }
  // Whether the UI wants keys for itself, such as for a text field.
  bool wants_keyboard() const;

  // Only for the hooks that ImGui calls.
  void AddItem(unsigned int id, const Vec2& min, const Vec2& max);
  void SetItemLabel(unsigned int id, const char* label);

 private:
  struct ContextDeleter {
    void operator()(ImGuiContext* context) const;
  };

  void Activate() const;
  void On(const ButtonEvent& event);
  void On(const MouseMoveEvent& event);
  void On(const ScrollEvent& event);
  void On(const TextEvent& event);
  void On(const FocusLostEvent& event);
  // For games only.
  void On(const GamepadAxisEvent& /*event*/) {}
  void On(const ActionEvent& /*event*/) {}
  void On(const AxisEvent& /*event*/) {}
  void SetScale(float scale);
  // Does what ImGui wants to be done with its textures of letters.
  void UpdateTextures();
  CanvasSource SourceOf(const ImTextureRef& texture) const;

  Clipboard clipboard_;
  std::string clipboard_text_;  // ImGui reads it after the function returned.
  std::unique_ptr<ImGuiContext, ContextDeleter> context_;
  float scale_ = 0;
  CursorShape cursor_ = CursorShape::kArrow;
  // By ImTextureData::UniqueID.
  std::unordered_map<int, std::shared_ptr<const CanvasImage>> images_;
  // Of this frame. ImTextureID is the index plus 1.
  std::vector<CanvasSource> sources_;
  std::vector<CanvasView> views_;
  std::vector<Item> items_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_IMGUI_HOST_H_
