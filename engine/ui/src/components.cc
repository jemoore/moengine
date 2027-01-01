#include "moengine/ui/components.h"

namespace moengine {

void RegisterUiComponents(ComponentRegistry& components) {
  components.types()
      .Enum<UiAnchor>("UiAnchor")
      .Value("top_left", UiAnchor::kTopLeft)
      .Value("top", UiAnchor::kTop)
      .Value("top_right", UiAnchor::kTopRight)
      .Value("left", UiAnchor::kLeft)
      .Value("center", UiAnchor::kCenter)
      .Value("right", UiAnchor::kRight)
      .Value("bottom_left", UiAnchor::kBottomLeft)
      .Value("bottom", UiAnchor::kBottom)
      .Value("bottom_right", UiAnchor::kBottomRight);
  components.types()
      .Enum<UiAlign>("UiAlign")
      .Value("left", UiAlign::kLeft)
      .Value("center", UiAlign::kCenter)
      .Value("right", UiAlign::kRight);
  components.Component<UiText>("UiText")
      .Doc("Text in front of the scene.")
      .Field("text", &UiText::text)
      .Field("font", &UiText::font)
      .Doc("Without one, or for letters that it lacks, a default font.")
      .Asset("Font")
      .Field("size", &UiText::size)
      .Doc("Height of a line, on a screen with 1080 rows.")
      .Range(1, 1000)
      .Unit("pixels")
      .Field("color", &UiText::color)
      .Field("anchor", &UiText::anchor)
      .Doc("Where on the screen it is.")
      .Field("offset", &UiText::offset)
      .Doc("From the anchor, right and down.")
      .Unit("pixels")
      .Field("align", &UiText::align)
      .Doc("How several lines are placed.");
  components.Component<UiImage>("UiImage")
      .Doc("An image in front of the scene.")
      .Field("texture", &UiImage::texture)
      .Asset("Texture")
      .Doc("Without one, the area has just the color.")
      .Field("color", &UiImage::color)
      .Field("size", &UiImage::size)
      .Range(0, 100'000)
      .Unit("pixels")
      .Field("anchor", &UiImage::anchor)
      .Doc("Where on the screen it is.")
      .Field("offset", &UiImage::offset)
      .Doc("From the anchor, right and down.")
      .Unit("pixels");
}

}  // namespace moengine
