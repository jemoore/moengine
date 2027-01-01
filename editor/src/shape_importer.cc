#include "moengine/editor/shape_importer.h"

#include <utility>

#include "moengine/assets/mesh.h"
#include "moengine/assets/original_file.h"
#include "moengine/core/json.h"
#include "moengine/editor/shape.h"
#include "moengine/editor/sound.h"
#include "moengine/reflect/fields.h"

namespace moengine {
namespace {

template <typename T>
StatusOr<T> ReadSource(const TypeRegistry& types,
                       const ImportContext& context) {
  if (!context.settings().empty()) {
    return Status(StatusCode::kInvalidArgument,
                  "settings: there are none for files of this kind");
  }
  MO_ASSIGN_OR_RETURN(const Json fields, ParseJson(context.source()));
  T value;
  MO_RETURN_IF_ERROR(SetFields(*types.Find<T>(), fields, &value));
  return value;
}

ImportResult Store(AssetType type, std::string file) {
  ImportResult result;
  result.assets.push_back({.key = "", .type = type, .file = std::move(file)});
  return result;
}

}  // namespace

ShapeImporter::ShapeImporter() { RegisterShapeTypes(types_); }

StatusOr<ImportResult> ShapeImporter::Import(ImportContext& context) const {
  MO_ASSIGN_OR_RETURN(const Shape shape, ReadSource<Shape>(types_, context));
  MO_ASSIGN_OR_RETURN(const Mesh mesh, BuildShape(shape));
  return Store(AssetType::kMesh, EncodeMesh(mesh));
}

SoundImporter::SoundImporter() { RegisterSoundTypes(types_); }

StatusOr<ImportResult> SoundImporter::Import(ImportContext& context) const {
  MO_ASSIGN_OR_RETURN(const Sound sound, ReadSource<Sound>(types_, context));
  MO_ASSIGN_OR_RETURN(const std::string wav, RenderSound(sound));
  return Store(AssetType::kAudio, EncodeOriginalFile(AssetType::kAudio, wav));
}

}  // namespace moengine
