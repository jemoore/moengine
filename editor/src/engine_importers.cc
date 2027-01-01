#include "moengine/editor/engine_importers.h"

#include <memory>

#include "moengine/editor/environment_importer.h"
#include "moengine/editor/gltf_importer.h"
#include "moengine/editor/material_importer.h"
#include "moengine/editor/original_importers.h"
#include "moengine/editor/shape_importer.h"
#include "moengine/editor/texture_importer.h"

namespace moengine {

void AddEngineImporters(AssetPipeline& pipeline,
                        const ComponentRegistry& components) {
  pipeline.AddImporter(std::make_unique<AudioImporter>());
  pipeline.AddImporter(std::make_unique<EnvironmentImporter>());
  pipeline.AddImporter(std::make_unique<FontImporter>());
  pipeline.AddImporter(std::make_unique<GltfImporter>());
  pipeline.AddImporter(std::make_unique<MaterialImporter>());
  pipeline.AddImporter(std::make_unique<PrefabImporter>(components));
  pipeline.AddImporter(std::make_unique<ScriptImporter>());
  pipeline.AddImporter(std::make_unique<ShapeImporter>());
  pipeline.AddImporter(std::make_unique<SoundImporter>());
  pipeline.AddImporter(std::make_unique<TextureImporter>());
}

}  // namespace moengine
