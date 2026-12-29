// Materials: how a surface reflects light. See docs/design/02-renderer.md,
// section 4.

#ifndef MOENGINE_ASSETS_MATERIAL_H_
#define MOENGINE_ASSETS_MATERIAL_H_

#include <string>
#include <string_view>

#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/reflect/references.h"
#include "moengine/reflect/type_registry.h"

namespace moengine {

enum class TextureWrap { kRepeat, kMirror, kClamp };
enum class TextureFilter { kLinear, kNearest };

// A texture and how it is placed on the surface.
struct TextureSlot {
  AssetRef texture;
  int uv_set = 0;  // Which texture coordinates of the mesh: 0 or 1.
  // Applied to the coordinates as scale, then rotation, then offset.
  Vec2 offset = Vec2(0);
  float rotation = 0;  // Radians, counterclockwise.
  Vec2 scale = Vec2(1);
  TextureWrap wrap_u = TextureWrap::kRepeat;
  TextureWrap wrap_v = TextureWrap::kRepeat;
  TextureFilter filter = TextureFilter::kLinear;
};

enum class AlphaMode {
  kOpaque,  // Ignores alpha.
  kMask,    // Visible where alpha is at least `alpha_cutoff`.
  kBlend,
};

// Each texture is multiplied with the value before it.
struct Material {
  Color base_color;
  TextureSlot base_color_texture;
  float metallic = 0;
  float roughness = 1;
  TextureSlot metallic_roughness_texture;  // Green is roughness, blue metallic.
  float normal_strength = 1;
  TextureSlot normal_texture;
  float occlusion_strength = 1;
  TextureSlot occlusion_texture;  // Red.
  Vec3 emissive = Vec3(0);        // Linear color.
  float emissive_strength = 1;
  TextureSlot emissive_texture;
  AlphaMode alpha_mode = AlphaMode::kOpaque;
  float alpha_cutoff = 0.5f;
  bool double_sided = false;
  bool unlit = false;  // Shows the base color as it is.
};

// Call once per registry, before using it with the functions below.
void RegisterMaterialTypes(TypeRegistry& types);

// Returns a cooked file. Fails if a value cannot be stored, such as NaN.
StatusOr<std::string> EncodeMaterial(const TypeRegistry& types,
                                     const Material& material);
StatusOr<Material> DecodeMaterial(const TypeRegistry& types,
                                  std::string_view file);

}  // namespace moengine

#endif  // MOENGINE_ASSETS_MATERIAL_H_
