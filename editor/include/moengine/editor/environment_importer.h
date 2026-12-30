// Imports Radiance files (.hdr) as environment maps.

#ifndef MOENGINE_EDITOR_ENVIRONMENT_IMPORTER_H_
#define MOENGINE_EDITOR_ENVIRONMENT_IMPORTER_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/editor/importer.h"
#include "moengine/reflect/type_registry.h"

namespace moengine {

struct EnvironmentSettings {
  // Per side of the six faces of the sky. Rounded down to a power of two.
  int max_size = 1024;
};

// Settings: the fields of EnvironmentSettings.
class EnvironmentImporter : public Importer {
 public:
  EnvironmentImporter();

  std::string_view name() const override { return "environment"; }
  uint32_t version() const override { return 1; }
  std::vector<std::string> extensions() const override { return {".hdr"}; }
  const StructInfo* settings_type() const override;
  StatusOr<ImportResult> Import(ImportContext& context) const override;

 private:
  TypeRegistry types_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_ENVIRONMENT_IMPORTER_H_
