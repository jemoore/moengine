#include "moengine/editor/environment_importer.h"

#include <bit>
#include <format>

#include "moengine/assets/environment_map.h"
#include "moengine/editor/environment_builder.h"
#include "moengine/editor/hdr_image.h"
#include "moengine/reflect/fields.h"

namespace moengine {

EnvironmentImporter::EnvironmentImporter() {
  types_.Struct<EnvironmentSettings>("EnvironmentSettings")
      .Field("max_size", &EnvironmentSettings::max_size)
      .Doc("Per side of the six faces of the sky.")
      .Range(kMinCubeSize, kMaxCubeSize)
      .Unit("pixels");
}

const StructInfo* EnvironmentImporter::settings_type() const {
  return types_.Find<EnvironmentSettings>();
}

StatusOr<ImportResult> EnvironmentImporter::Import(
    ImportContext& context) const {
  EnvironmentSettings settings;
  MO_RETURN_IF_ERROR(SetFields(*types_.Find<EnvironmentSettings>(),
                               context.settings(), &settings)
                         .WithContext("settings"));
  MO_ASSIGN_OR_RETURN(const HdrImage image, DecodeHdrImage(context.source()));
  if (image.width != 2 * image.height) {
    return Status(StatusCode::kInvalidArgument,
                  std::format("a panorama is twice as wide as high, but this "
                              "image has {} x {} pixels",
                              image.width, image.height));
  }
  const BuiltEnvironment built = BuildEnvironment(
      image, std::bit_floor(static_cast<uint32_t>(settings.max_size)));
  ImportResult result;
  if (built.has_sun) {
    result.warnings.emplace_back(
        "the image contains a bright sun, so a directional light for the sun "
        "would light everything twice");
  }
  result.assets.push_back({.key = "",
                           .type = AssetType::kEnvironment,
                           .file = EncodeEnvironmentMap(built.map)});
  return result;
}

}  // namespace moengine
