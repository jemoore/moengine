// Imports glTF 2.0 files (.gltf and .glb).
//
// The result is a prefab with the nodes of the default scene, which has the ID
// of the file, and the meshes, materials and textures that it uses. See
// docs/design/03-assets-scenes-export.md, section 3, for what is supported.

#ifndef MOENGINE_EDITOR_GLTF_IMPORTER_H_
#define MOENGINE_EDITOR_GLTF_IMPORTER_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/editor/importer.h"
#include "moengine/reflect/type_registry.h"
#include "moengine/scene/component_registry.h"

namespace moengine {

// Of the text in cooked prefabs, which is that of a prefab file.
inline constexpr uint32_t kCookedPrefabVersion = 1;

struct GltfSettings {
  float scale = 1;     // Of the whole prefab.
  bool lights = true;  // Whether to import lights.
  int max_texture_size = 4096;
};

// Settings: the fields of GltfSettings.
class GltfImporter : public Importer {
 public:
  GltfImporter();

  std::string_view name() const override { return "gltf"; }
  uint32_t version() const override { return 1; }
  std::vector<std::string> extensions() const override {
    return {".gltf", ".glb"};
  }
  StatusOr<ImportResult> Import(ImportContext& context) const override;

 private:
  TypeRegistry types_;  // Settings and materials.
  ComponentRegistry components_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_GLTF_IMPORTER_H_
