#include "moengine/editor/original_importers.h"

#include "moengine/assets/original_file.h"
#include "moengine/audio/audio_info.h"
#include "moengine/core/log.h"
#include "moengine/scene/scene_file.h"
#include "moengine/script/function_registry.h"
#include "moengine/script/script_vm.h"
#include "moengine/ui/font_file.h"

namespace moengine {
namespace {

Status CheckNoSettings(const ImportContext& context) {
  if (context.settings().empty()) return OkStatus();
  return Status(StatusCode::kInvalidArgument,
                "settings: there are none for files of this kind");
}

ImportResult Store(const ImportContext& context, AssetType type) {
  ImportResult result;
  result.assets.push_back({.key = "",
                           .type = type,
                           .file = EncodeOriginalFile(type, context.source())});
  return result;
}

}  // namespace

StatusOr<ImportResult> ScriptImporter::Import(ImportContext& context) const {
  MO_RETURN_IF_ERROR(CheckNoSettings(context));
  Logger logger;
  const FunctionRegistry functions;
  ScriptVm vm(functions, {.logger = &logger, .load_module = nullptr});
  MO_RETURN_IF_ERROR(vm.Load(context.source(), context.path()).status());
  return Store(context, AssetType::kScript);
}

StatusOr<ImportResult> AudioImporter::Import(ImportContext& context) const {
  MO_RETURN_IF_ERROR(CheckNoSettings(context));
  MO_RETURN_IF_ERROR(CheckAudioFile(context.source()).status());
  return Store(context, AssetType::kAudio);
}

StatusOr<ImportResult> FontImporter::Import(ImportContext& context) const {
  MO_RETURN_IF_ERROR(CheckNoSettings(context));
  MO_RETURN_IF_ERROR(CheckFontFile(context.source()));
  return Store(context, AssetType::kFont);
}

StatusOr<ImportResult> PrefabImporter::Import(ImportContext& context) const {
  MO_RETURN_IF_ERROR(CheckNoSettings(context));
  MO_RETURN_IF_ERROR(
      ParsePrefab(components_, context.source(), /*prefabs=*/nullptr).status());
  return Store(context, AssetType::kPrefab);
}

}  // namespace moengine
