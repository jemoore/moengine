// Imports materials that were made in the editor or by hand.

#ifndef MOENGINE_EDITOR_MATERIAL_IMPORTER_H_
#define MOENGINE_EDITOR_MATERIAL_IMPORTER_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/editor/importer.h"
#include "moengine/reflect/type_registry.h"

namespace moengine {

// The file is a JSON object with the fields of Material that differ from their
// defaults. There are no settings.
class MaterialImporter : public Importer {
 public:
  MaterialImporter();

  std::string_view name() const override { return "material"; }
  uint32_t version() const override { return 1; }
  std::vector<std::string> extensions() const override {
    return {".material.json"};
  }
  StatusOr<ImportResult> Import(ImportContext& context) const override;

 private:
  TypeRegistry types_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_MATERIAL_IMPORTER_H_
