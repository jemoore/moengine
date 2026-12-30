// How importers turn source files into cooked assets.

#ifndef MOENGINE_EDITOR_IMPORTER_H_
#define MOENGINE_EDITOR_IMPORTER_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/assets/content_hash.h"
#include "moengine/assets/cooked_file.h"
#include "moengine/core/file_system.h"
#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/reflect/references.h"
#include "moengine/reflect/type_info.h"

namespace moengine {

struct ImportedAsset {
  // Identifies the asset within its source file, for example "mesh/Crate". Its
  // ID is derived from this, so it should stay the same when the file is
  // exported again. Empty for the main asset, which has the ID of the file.
  std::string key;
  AssetType type = AssetType::kMesh;
  std::string file;  // From EncodeCookedFile.
};

struct ImportResult {
  std::vector<ImportedAsset> assets;
  std::vector<std::string> warnings;
};

// The ID of the asset with this key in the source file with the ID `source`.
// Projects depend on the result, so it must never change.
AssetId ImportedAssetId(const AssetId& source, std::string_view key);

// The input of one import. Records which other files are read, because a change
// to them requires a new import.
class ImportContext {
 public:
  // The arguments must outlive the context.
  ImportContext(const FileSystem& files, const AssetId& id,
                std::string_view path, std::string_view source,
                const Json& settings)
      : files_(files),
        id_(id),
        path_(path),
        source_(source),
        settings_(settings) {}

  // The ID that the asset with this key will have, for references to it.
  AssetId IdOf(std::string_view key) const { return ImportedAssetId(id_, key); }

  std::string_view path() const { return path_; }
  std::string_view source() const { return source_; }
  // The importer must report unknown and invalid settings as errors.
  const Json& settings() const { return settings_; }

  // Reads a file that the source refers to, with a path relative to the source.
  // ".." is allowed as long as the path stays inside the project.
  StatusOr<std::string> ReadDependency(std::string_view relative_path);

  // By path in the project. No hash means that the file could not be read, and
  // that it has to be tried again once it exists.
  const std::map<std::string, std::optional<ContentHash>>& dependencies()
      const {
    return dependencies_;
  }

 private:
  const FileSystem& files_;
  AssetId id_;
  std::string_view path_;
  std::string_view source_;
  const Json& settings_;
  std::map<std::string, std::optional<ContentHash>> dependencies_;
};

// Imports must depend only on what the context provides, so that the same input
// always gives the same bytes. They may run on several threads at once.
class Importer {
 public:
  virtual ~Importer() = default;

  // Unique and permanent, for example "texture".
  virtual std::string_view name() const = 0;
  // Must grow whenever the output for the same input changes.
  virtual uint32_t version() const = 0;
  // Lower case with the dot, for example ".png" or ".material.json". If several
  // match a file, the longest one counts.
  virtual std::vector<std::string> extensions() const = 0;

  // The struct of the settings, or null if there are none.
  virtual const StructInfo* settings_type() const { return nullptr; }

  // The source may be damaged or malicious.
  virtual StatusOr<ImportResult> Import(ImportContext& context) const = 0;
};

// Finds the file to which `relative_path` in the file `from` refers.
// kPermissionDenied if it is outside the project.
StatusOr<std::string> ResolveRelativePath(std::string_view from,
                                          std::string_view relative_path);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_IMPORTER_H_
