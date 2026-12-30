// All importers of the engine.

#ifndef MOENGINE_EDITOR_ENGINE_IMPORTERS_H_
#define MOENGINE_EDITOR_ENGINE_IMPORTERS_H_

#include "moengine/editor/asset_pipeline.h"
#include "moengine/scene/component_registry.h"

namespace moengine {

// Call it before the first Refresh. `components` must outlive the pipeline.
void AddEngineImporters(AssetPipeline& pipeline,
                        const ComponentRegistry& components);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_ENGINE_IMPORTERS_H_
