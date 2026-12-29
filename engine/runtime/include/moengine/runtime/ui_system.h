// Places the UI of the game on the screen as part of the main loop.

#ifndef MOENGINE_RUNTIME_UI_SYSTEM_H_
#define MOENGINE_RUNTIME_UI_SYSTEM_H_

#include <functional>
#include <memory>
#include <optional>
#include <string_view>

#include "moengine/core/math.h"
#include "moengine/reflect/references.h"
#include "moengine/renderer/render_scene.h"
#include "moengine/runtime/engine.h"
#include "moengine/scene/scene.h"
#include "moengine/ui/ui.h"

namespace moengine {

// RenderSystem draws what this makes.
class UiSystem : public System {
 public:
  struct Options {
    Ui::Options ui;
    // The size of the picture in pixels, usually that of the window. Without
    // it, or while a window has none, the size is 1920 by 1080.
    std::function<Vec2()> screen_size;
  };

  explicit UiSystem(Options options);

  std::string_view name() const override { return "ui"; }

  Vec2 ScreenSize() const;
  // In pixels. Nothing if the entity has no element.
  std::optional<UiRect> BoundsOf(const Scene& scene, Entity entity);
  // Whether a point, such as that of the mouse, is inside of the element of the
  // entity. Elements in front of it make no difference.
  bool IsAt(const Scene& scene, Entity entity, const Vec2& point);

  RenderOverlay Draw(const Scene& scene);

  void ForgetFont(const AssetId& font) { ui_.ForgetFont(font); }

 private:
  const std::function<Vec2()> screen_size_;
  Ui ui_;
  std::shared_ptr<const UiAtlas> atlas_;  // `drawn_atlas_` was made from it.
  std::shared_ptr<const OverlayAtlas> drawn_atlas_;
};

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_UI_SYSTEM_H_
