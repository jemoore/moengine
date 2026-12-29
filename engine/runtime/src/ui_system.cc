#include "moengine/runtime/ui_system.h"

#include <utility>

namespace moengine {

UiSystem::UiSystem(Options options)
    : screen_size_(std::move(options.screen_size)),
      ui_(std::move(options.ui)) {}

Vec2 UiSystem::ScreenSize() const {
  const Vec2 size = screen_size_ ? screen_size_() : Vec2(0);
  return size.x > 0 && size.y > 0 ? size : Vec2(1920, 1080);
}

std::optional<UiRect> UiSystem::BoundsOf(const Scene& scene, Entity entity) {
  return ui_.BoundsOf(scene, entity, ScreenSize());
}

bool UiSystem::IsAt(const Scene& scene, Entity entity, const Vec2& point) {
  const std::optional<UiRect> bounds = BoundsOf(scene, entity);
  return bounds && bounds->Contains(point);
}

RenderOverlay UiSystem::Draw(const Scene& scene) {
  RenderOverlay overlay{.size = ScreenSize(), .quads = {}, .atlas = nullptr};
  const UiFrame frame = ui_.Draw(scene, overlay.size);
  overlay.quads.reserve(frame.quads.size());
  for (const UiQuad& quad : frame.quads) {
    overlay.quads.push_back({.min = quad.rect.min,
                             .max = quad.rect.max,
                             .uv_min = quad.uv.min,
                             .uv_max = quad.uv.max,
                             .color = quad.color,
                             .texture = quad.texture,
                             .is_glyph = quad.is_glyph});
  }
  if (frame.atlas != atlas_) {
    atlas_ = frame.atlas;
    drawn_atlas_ = std::make_shared<const OverlayAtlas>(
        OverlayAtlas{.width = atlas_->width,
                     .height = atlas_->height,
                     .pixels = atlas_->pixels});
  }
  overlay.atlas = drawn_atlas_;
  return overlay;
}

}  // namespace moengine
