// Imports files that are stored as they are, after checking them. None of them
// has settings.

#ifndef MOENGINE_EDITOR_ORIGINAL_IMPORTERS_H_
#define MOENGINE_EDITOR_ORIGINAL_IMPORTERS_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/editor/importer.h"
#include "moengine/scene/component_registry.h"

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

// Refuses prefabs with mistakes. Other prefabs inside it are not read, since
// they can change later.
class PrefabImporter : public Importer {
 public:
  // `components` must outlive it.
  explicit PrefabImporter(const ComponentRegistry& components)
      : components_(components) {}

  std::string_view name() const override { return "prefab"; }
  uint32_t version() const override { return 1; }
  std::vector<std::string> extensions() const override {
    return {".prefab.json"};
  }
  StatusOr<ImportResult> Import(ImportContext& context) const override;

 private:
  const ComponentRegistry& components_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_ORIGINAL_IMPORTERS_H_
