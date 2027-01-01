// Imports meshes and sounds that were made in the editor or by hand.

#ifndef MOENGINE_EDITOR_SHAPE_IMPORTER_H_
#define MOENGINE_EDITOR_SHAPE_IMPORTER_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/editor/importer.h"
#include "moengine/reflect/type_registry.h"

namespace moengine {

// The file is a JSON object with the fields of Shape that differ from their
// defaults. There are no settings.
class ShapeImporter : public Importer {
 public:
  ShapeImporter();

  std::string_view name() const override { return "shape"; }
  uint32_t version() const override { return 1; }
  std::vector<std::string> extensions() const override {
    return {".mesh.json"};
  }
  StatusOr<ImportResult> Import(ImportContext& context) const override;

 private:
  TypeRegistry types_;
};

// The same with the fields of Sound.
class SoundImporter : public Importer {
 public:
  SoundImporter();

  std::string_view name() const override { return "sound"; }
  uint32_t version() const override { return 1; }
  std::vector<std::string> extensions() const override {
    return {".sound.json"};
  }
  StatusOr<ImportResult> Import(ImportContext& context) const override;

 private:
  TypeRegistry types_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SHAPE_IMPORTER_H_
