// The scene in 3D.

#ifndef MOENGINE_EDITOR_UI_SRC_VIEWPORT_PANEL_H_
#define MOENGINE_EDITOR_UI_SRC_VIEWPORT_PANEL_H_

#include <imgui.h>
// After imgui.h, which it needs.
#include <ImGuizmo.h>

#include <functional>
#include <optional>
#include <vector>

#include "imgui_host.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/renderer/render_scene.h"
#include "ui_context.h"
#include "viewport_camera.h"

namespace moengine {

class ViewportPanel {
 public:
  // See Renderer::FindObject.
  using FindObject = std::function<StatusOr<std::optional<size_t>>(
      const RenderScene& scene, uint32_t width, uint32_t height, uint32_t x,
      uint32_t y)>;

  // Without `find_object`, clicking selects nothing.
  explicit ViewportPanel(FindObject find_object)
      : find_object_(std::move(find_object)) {}

  void Draw(UiContext& context, ImGuiHost& host);

  // Whether the user drags a handle right now.
  bool is_dragging() const { return !dragged_.empty(); }
  // Whether keys are for flying around.
  bool is_flying() const { return movement_ == Movement::kFly; }

  // For tests.
  ViewportCamera& camera() { return camera_; }
  const Vec2& image_min() const { return image_min_; }
  const Vec2& image_size() const { return image_size_; }

 private:
  enum class Movement { kNone, kFly, kOrbit, kPan };

  // Something that moves with the handles, as it was when that began.
  struct Dragged {
    EntityId id;
    Mat4 world = Mat4(1);
    Mat4 world_from_parent = Mat4(1);
    Vec3 scale = Vec3(1);
  };

  void DrawTools();
  // Where something is put that is dropped at a place in the window.
  Vec3 OnGround(const Vec2& pointer) const;
  void MoveCamera(UiContext& context, bool is_hovered);
  // Returns whether the pointer is on a handle or uses one.
  bool DrawHandles(UiContext& context, const Scene& scene);
  void MoveDragged(UiContext& context);
  void Select(UiContext& context, const Scene& scene,
              const RenderScene& picture);

  const FindObject find_object_;
  ViewportCamera camera_;
  Movement movement_ = Movement::kNone;
  Vec2 image_min_ = Vec2(0);
  Vec2 image_size_ = Vec2(0);

  ImGuizmo::OPERATION operation_ = ImGuizmo::TRANSLATE;
  bool in_world_space_ = true;
  bool snaps_ = false;
  bool pressed_handles_ = false;  // With the last press of the button.
  std::vector<Dragged> dragged_;  // Empty if nothing is dragged.
  Mat4 handle_start_ = Mat4(1);
  Mat4 handle_ = Mat4(1);
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_VIEWPORT_PANEL_H_
