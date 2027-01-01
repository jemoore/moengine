// Components for scores, messages and menus in front of the scene.

#ifndef MOENGINE_UI_COMPONENTS_H_
#define MOENGINE_UI_COMPONENTS_H_

#include <cstdint>
#include <string>

#include "moengine/core/math.h"
#include "moengine/reflect/references.h"
#include "moengine/scene/component_registry.h"

namespace moengine {

// A point of the screen, and the same point of the element that is placed
// there.
enum class UiAnchor : uint8_t {
  kTopLeft,
  kTop,
  kTopRight,
  kLeft,
  kCenter,
  kRight,
  kBottomLeft,
  kBottom,
  kBottomRight,
};

enum class UiAlign : uint8_t { kLeft, kCenter, kRight };

// Lengths are in pixels of a screen that is this high. Other screens show
// everything larger or smaller.
inline constexpr float kUiReferenceHeight = 1080;

struct UiText {
  std::string text;
  AssetRef font;  // Without one, or for letters that it lacks, the default.
  float size = 48;
  Color color;
  UiAnchor anchor = UiAnchor::kTopLeft;
  Vec2 offset = Vec2(0);           // From the anchor, right and down.
  UiAlign align = UiAlign::kLeft;  // Of the lines, if there are several.
  bool visible = true;
};

struct UiImage {
  AssetRef texture;  // Without one, the area has just the color.
  Color color;
  Vec2 size = Vec2(100);
  UiAnchor anchor = UiAnchor::kTopLeft;
  Vec2 offset = Vec2(0);
  bool visible = true;
};

void RegisterUiComponents(ComponentRegistry& components);

}  // namespace moengine

#endif  // MOENGINE_UI_COMPONENTS_H_
