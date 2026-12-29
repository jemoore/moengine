// Imports files that are stored as they are, after checking them. None of them
// has settings.

#ifndef MOENGINE_EDITOR_ORIGINAL_IMPORTERS_H_
#define MOENGINE_EDITOR_ORIGINAL_IMPORTERS_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/editor/importer.h"

namespace moengine {

// Refuses scripts that Lua cannot compile. Does not run them.
class ScriptImporter : public Importer {
 public:
  std::string_view name() const override { return "script"; }
  uint32_t version() const override { return 1; }
  std::vector<std::string> extensions() const override { return {".lua"}; }
  StatusOr<ImportResult> Import(ImportContext& context) const override;
};

class AudioImporter : public Importer {
 public:
  std::string_view name() const override { return "audio"; }
  uint32_t version() const override { return 1; }
  std::vector<std::string> extensions() const override {
    return {".wav", ".flac", ".mp3", ".ogg"};
  }
  StatusOr<ImportResult> Import(ImportContext& context) const override;
};

class FontImporter : public Importer {
 public:
  std::string_view name() const override { return "font"; }
  uint32_t version() const override { return 1; }
  std::vector<std::string> extensions() const override {
    return {".ttf", ".otf"};
  }
  StatusOr<ImportResult> Import(ImportContext& context) const override;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_ORIGINAL_IMPORTERS_H_
