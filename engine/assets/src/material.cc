#include "moengine/assets/material.h"

#include "moengine/assets/cooked_file.h"
#include "moengine/core/check.h"
#include "moengine/core/json.h"
#include "moengine/reflect/fields.h"

namespace moengine {
namespace {

constexpr uint32_t kVersion = 1;

const StructInfo& MaterialInfo(const TypeRegistry& types) {
  const StructInfo* const info = types.Find<Material>();
  MO_CHECK(info != nullptr, "call RegisterMaterialTypes first");
  return *info;
}

}  // namespace

void RegisterMaterialTypes(TypeRegistry& types) {
  types.Enum<TextureWrap>("TextureWrap")
      .Value("repeat", TextureWrap::kRepeat)
      .Value("mirror", TextureWrap::kMirror)
      .Value("clamp", TextureWrap::kClamp);
  types.Enum<TextureFilter>("TextureFilter")
      .Value("linear", TextureFilter::kLinear)
      .Value("nearest", TextureFilter::kNearest);
  types.Enum<AlphaMode>("AlphaMode")
      .Value("opaque", AlphaMode::kOpaque)
      .Value("mask", AlphaMode::kMask)
      .Value("blend", AlphaMode::kBlend);
  types.Struct<TextureSlot>("TextureSlot")
      .Doc("A texture and how it is placed on the surface.")
      .Field("texture", &TextureSlot::texture)
      .Asset("texture")
      .Field("uv_set", &TextureSlot::uv_set)
      .Doc("Which texture coordinates of the mesh to use.")
      .Range(0, 1)
      .Field("offset", &TextureSlot::offset)
      .Field("rotation", &TextureSlot::rotation)
      .Unit("rad")
      .Field("scale", &TextureSlot::scale)
      .Field("wrap_u", &TextureSlot::wrap_u)
      .Field("wrap_v", &TextureSlot::wrap_v)
      .Field("filter", &TextureSlot::filter);
  types.Struct<Material>("Material")
      .Doc("How a surface reflects light.")
      .Field("base_color", &Material::base_color)
      .Range(0, 1)
      .Field("base_color_texture", &Material::base_color_texture)
      .Field("metallic", &Material::metallic)
      .Doc("0 for everything but bare metal.")
      .Range(0, 1)
      .Field("roughness", &Material::roughness)
      .Doc("0 is a mirror, 1 is matte.")
      .Range(0, 1)
      .Field("metallic_roughness_texture",
             &Material::metallic_roughness_texture)
      .Doc("Green is roughness, blue is metallic.")
      .Field("normal_strength", &Material::normal_strength)
      .Field("normal_texture", &Material::normal_texture)
      .Field("occlusion_strength", &Material::occlusion_strength)
      .Range(0, 1)
      .Field("occlusion_texture", &Material::occlusion_texture)
      .Doc("Red darkens ambient light.")
      .Field("emissive", &Material::emissive)
      .Doc("Color of the light that the surface gives off.")
      .Range(0, 1)
      .Field("emissive_strength", &Material::emissive_strength)
      .Range(0, 1e6)
      .Field("emissive_texture", &Material::emissive_texture)
      .Field("alpha_mode", &Material::alpha_mode)
      .Field("alpha_cutoff", &Material::alpha_cutoff)
      .Doc("With the alpha mode \"mask\", what is below is invisible.")
      .Range(0, 1)
      .Field("double_sided", &Material::double_sided)
      .Field("unlit", &Material::unlit)
      .Doc("Shows the base color without any lighting.");
}

StatusOr<std::string> EncodeMaterial(const TypeRegistry& types,
                                     const Material& material) {
  MO_ASSIGN_OR_RETURN(
      const Json fields,
      GetFields(MaterialInfo(types), &material, FieldSelection::kChanged));
  MO_ASSIGN_OR_RETURN(const std::string text,
                      WriteJson(fields, JsonStyle::kCompact));
  return EncodeCookedFile(AssetType::kMaterial, kVersion, text);
}

StatusOr<Material> DecodeMaterial(const TypeRegistry& types,
                                  std::string_view file) {
  MO_ASSIGN_OR_RETURN(const std::string_view text,
                      DecodeCookedFile(file, AssetType::kMaterial, kVersion));
  MO_ASSIGN_OR_RETURN(const Json fields, ParseJson(text));
  Material material;
  MO_RETURN_IF_ERROR(SetFields(MaterialInfo(types), fields, &material));
  return material;
}

}  // namespace moengine
