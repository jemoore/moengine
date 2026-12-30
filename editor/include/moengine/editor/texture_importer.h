// Imports PNG and JPEG files as textures.

#ifndef MOENGINE_EDITOR_TEXTURE_IMPORTER_H_
#define MOENGINE_EDITOR_TEXTURE_IMPORTER_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/editor/importer.h"
#include "moengine/reflect/type_registry.h"

namespace moengine {

// Settings: those of TextureSettings, with "usage" being "color", "data" or
// "normal".
class TextureImporter : public Importer {
 public:
  TextureImporter();

  std::string_view name() const override { return "texture"; }
  uint32_t version() const override { return 1; }
  std::vector<std::string> extensions() const override {
    return {".png", ".jpg", ".jpeg"};
  }
  const StructInfo* settings_type() const override;
  StatusOr<ImportResult> Import(ImportContext& context) const override;

 private:
  TypeRegistry types_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_TEXTURE_IMPORTER_H_
