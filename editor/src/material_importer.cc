#include "moengine/editor/material_importer.h"

#include <utility>

#include "moengine/assets/material.h"
#include "moengine/core/json.h"
#include "moengine/reflect/fields.h"

namespace moengine {

MaterialImporter::MaterialImporter() { RegisterMaterialTypes(types_); }

StatusOr<ImportResult> MaterialImporter::Import(ImportContext& context) const {
  if (!context.settings().empty()) {
    return Status(StatusCode::kInvalidArgument,
                  "settings: there are none for materials");
  }
  MO_ASSIGN_OR_RETURN(const Json fields, ParseJson(context.source()));
  Material material;
  MO_RETURN_IF_ERROR(SetFields(*types_.Find<Material>(), fields, &material));
  MO_ASSIGN_OR_RETURN(std::string file, EncodeMaterial(types_, material));
  ImportResult result;
  result.assets.push_back(
      {.key = "", .type = AssetType::kMaterial, .file = std::move(file)});
  return result;
}

}  // namespace moengine
