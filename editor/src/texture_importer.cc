#include "moengine/editor/texture_importer.h"

#include "moengine/assets/texture.h"
#include "moengine/editor/image.h"
#include "moengine/editor/texture_builder.h"
#include "moengine/reflect/fields.h"

namespace moengine {

TextureImporter::TextureImporter() {
  types_.Enum<TextureUsage>("TextureUsage")
      .Value("color", TextureUsage::kColor)
      .Value("data", TextureUsage::kData)
      .Value("normal", TextureUsage::kNormal);
  types_.Struct<TextureSettings>("TextureSettings")
      .Field("usage", &TextureSettings::usage)
      .Doc("What the pixels mean.")
      .Field("max_size", &TextureSettings::max_size)
      .Doc("Larger images are scaled down.")
      .Range(1, kMaxTextureSize)
      .Unit("pixels")
      .Field("mipmaps", &TextureSettings::mipmaps)
      .Doc("Smaller versions for distant surfaces. Not needed for UI.");
}

const StructInfo* TextureImporter::settings_type() const {
  return types_.Find<TextureSettings>();
}

StatusOr<ImportResult> TextureImporter::Import(ImportContext& context) const {
  TextureSettings settings;
  MO_RETURN_IF_ERROR(
      SetFields(*types_.Find<TextureSettings>(), context.settings(), &settings)
          .WithContext("settings"));
  MO_ASSIGN_OR_RETURN(const DecodedImage image, DecodeImage(context.source()));
  ImportResult result;
  result.assets.push_back(
      {.key = "",
       .type = AssetType::kTexture,
       .file = EncodeTexture(BuildTexture(image, settings))});
  return result;
}

}  // namespace moengine
