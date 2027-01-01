#include "moengine/ui/ui.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>

#include "embedded/DefaultFont.h"
#include "font.h"
#include "glyph_atlas.h"
#include "moengine/assets/original_file.h"
#include "moengine/core/check.h"
#include "moengine/ui/components.h"
#include "text_layout.h"

namespace moengine {
namespace {

constexpr float kMaxFontSize = 1000;  // In pixels of the screen.

// How far a point is from the left and the top, from 0 to 1.
Vec2 ShareOf(UiAnchor anchor) {
  const int index = static_cast<int>(anchor);
  return Vec2(index % 3, index / 3) * 0.5f;
}

bool IsFinite(const Vec2& v) {
  return std::isfinite(v.x) && std::isfinite(v.y);
}

UiRect Place(const Vec2& screen, UiAnchor anchor, const Vec2& offset,
             const Vec2& size) {
  const Vec2 share = ShareOf(anchor);
  const Vec2 min =
      screen * share + offset * (screen.y / kUiReferenceHeight) - size * share;
  return {.min = min, .max = min + size};
}

std::unique_ptr<const Font> OpenDefaultFont() {
  const auto& bytes = embedded::kDefaultFont;
  StatusOr<std::unique_ptr<const Font>> font =
      Font::Open(std::string(bytes.begin(), bytes.end()));
  MO_CHECK(font.ok(), font.status().ToString());
  return *std::move(font);
}

}  // namespace

class Ui::Impl {
 public:
  explicit Impl(Options options)
      : options_(std::move(options)),
        default_font_(OpenDefaultFont()),
        atlas_(options_.atlas_size) {
    MO_CHECK(options_.logger, "a logger is required");
    MO_CHECK(options_.load_asset, "an asset loader is required");
  }

  UiFrame Draw(const Scene& scene, const Vec2& size) {
    UiFrame frame;
    if (!IsUsable(size)) return frame;
    if (!DrawAll(scene, size, frame)) {
      // Letters that are no longer used may take the space.
      atlas_.Clear();
      const bool fits = DrawAll(scene, size, frame);
      if (!fits && !reported_atlas_) {
        options_.logger->Warning(
            "ui",
            "there is no room for all letters; use fewer or smaller ones");
      }
      reported_atlas_ = !fits;
    }
    frame.atlas = atlas_.image();
    return frame;
  }

  std::optional<UiRect> BoundsOf(const Scene& scene, Entity entity,
                                 const Vec2& size) {
    if (!IsUsable(size) || !scene.IsAlive(entity)) return std::nullopt;
    std::optional<UiRect> bounds;
    if (const auto* const image = scene.TryGet<UiImage>(entity)) {
      bounds = RectOf(*image, size);
    }
    if (const auto* const text = scene.TryGet<UiText>(entity)) {
      const std::optional<Element> element = LayOut(*text, size);
      if (element && bounds) {
        bounds->min = glm::min(bounds->min, element->rect.min);
        bounds->max = glm::max(bounds->max, element->rect.max);
      } else if (element) {
        bounds = element->rect;
      }
    }
    return bounds;
  }

  void ForgetFont(const AssetId& id) {
    // Its glyphs are found by its address, which another font may get.
    if (fonts_.erase(id) > 0) atlas_.Clear();
  }

 private:
  struct Element {
    UiRect rect;
    float size = 0;  // Of the font, in pixels.
    TextLayout layout;
  };

  static bool IsUsable(const Vec2& size) {
    return IsFinite(size) && size.x > 0 && size.y > 0;
  }

  // Returns false if some letters had no room in the atlas.
  bool DrawAll(const Scene& scene, const Vec2& size, UiFrame& frame) {
    frame.quads.clear();
    bool any = false;
    scene.ForEach<UiText>([&](Entity, const UiText&) { any = true; });
    scene.ForEach<UiImage>([&](Entity, const UiImage&) { any = true; });
    if (!any) return true;  // Saves the time for the order.
    bool fits = true;
    for (const Entity entity : scene.InOrder()) {
      if (const auto* const image = scene.TryGet<UiImage>(entity)) {
        if (const std::optional<UiRect> rect = RectOf(*image, size)) {
          frame.quads.push_back({.rect = *rect,
                                 .color = image->color,
                                 .texture = image->texture.id});
        }
      }
      if (const auto* const text = scene.TryGet<UiText>(entity)) {
        fits &= DrawText(*text, size, frame.quads);
      }
    }
    return fits;
  }

  bool DrawText(const UiText& text, const Vec2& size,
                std::vector<UiQuad>& quads) {
    const std::optional<Element> element = LayOut(text, size);
    if (!element) return true;
    bool fits = true;
    for (const PlacedGlyph& placed : element->layout.glyphs) {
      const GlyphAtlas::Glyph* const glyph =
          atlas_.Find(*placed.font, placed.glyph, element->size);
      if (!glyph) {
        fits = false;
        continue;
      }
      if (glyph->size.x == 0) continue;
      // Between pixels, letters would be blurred.
      const Vec2 min =
          glm::round(element->rect.min + placed.position) + glyph->offset;
      quads.push_back({.rect = {.min = min, .max = min + glyph->size},
                       .uv = {.min = glyph->uv_min, .max = glyph->uv_max},
                       .color = text.color,
                       .is_glyph = true});
    }
    return fits;
  }

  static std::optional<UiRect> RectOf(const UiImage& image,
                                      const Vec2& screen) {
    if (!image.visible || !IsFinite(image.size) || !IsFinite(image.offset)) {
      return std::nullopt;
    }
    const Vec2 size =
        glm::max(image.size, Vec2(0)) * (screen.y / kUiReferenceHeight);
    return Place(screen, image.anchor, image.offset, size);
  }

  std::optional<Element> LayOut(const UiText& text, const Vec2& screen) {
    if (!text.visible || text.text.empty() || !IsFinite(text.offset) ||
        !std::isfinite(text.size) || text.size <= 0) {
      return std::nullopt;
    }
    Element element;
    // Few different sizes, so that fewer glyphs are needed when it changes.
    const float size = text.size * screen.y / kUiReferenceHeight;
    element.size = std::clamp(std::round(size * 4) / 4, 1.0f, kMaxFontSize);
    element.layout =
        LayOutText(text.text, {&FindFont(text.font), &*default_font_},
                   element.size, text.align);
    element.rect = Place(screen, text.anchor, text.offset, element.layout.size);
    return element;
  }

  // The default font if it cannot be loaded, which is logged once.
  const Font& FindFont(const AssetRef& asset) {
    if (asset.id.is_nil()) return *default_font_;
    const auto [it, is_new] = fonts_.try_emplace(asset.id);
    if (is_new) {
      StatusOr<std::unique_ptr<const Font>> font = Load(asset.id);
      if (font.ok()) {
        it->second = *std::move(font);
      } else {
        options_.logger->Error("ui", font.status().message(),
                               {{"font", asset.path}});
      }
    }
    return it->second ? *it->second : *default_font_;
  }

  StatusOr<std::unique_ptr<const Font>> Load(const AssetId& id) const {
    MO_ASSIGN_OR_RETURN(const std::string file, options_.load_asset(id));
    MO_ASSIGN_OR_RETURN(std::string source,
                        DecodeOriginalFile(file, AssetType::kFont));
    return Font::Open(std::move(source));
  }

  const Options options_;
  const std::unique_ptr<const Font> default_font_;
  std::map<AssetId, std::unique_ptr<const Font>> fonts_;
  GlyphAtlas atlas_;
  bool reported_atlas_ = false;
};

Ui::Ui(Options options) : impl_(std::make_unique<Impl>(std::move(options))) {}
Ui::~Ui() = default;

UiFrame Ui::Draw(const Scene& scene, const Vec2& size) {
  return impl_->Draw(scene, size);
}
std::optional<UiRect> Ui::BoundsOf(const Scene& scene, Entity entity,
                                   const Vec2& size) {
  return impl_->BoundsOf(scene, entity, size);
}
void Ui::ForgetFont(const AssetId& font) { impl_->ForgetFont(font); }

}  // namespace moengine
