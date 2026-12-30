// Imports the source files of a project and caches the results.

#ifndef MOENGINE_EDITOR_ASSET_PIPELINE_H_
#define MOENGINE_EDITOR_ASSET_PIPELINE_H_

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/assets/content_hash.h"
#include "moengine/assets/cooked_file.h"
#include "moengine/core/file_system.h"
#include "moengine/core/status.h"
#include "moengine/editor/asset_meta.h"
#include "moengine/editor/importer.h"
#include "moengine/reflect/references.h"

namespace moengine {

struct AssetInfo {
  AssetId id;
  AssetType type = AssetType::kMesh;
  // For people: "models/crate.glb", or "models/crate.glb#mesh/Crate" for one of
  // several assets in a file. Relative to the assets directory.
  std::string path;
};

// A source file, from which one or more assets are made.
struct AssetSource {
  AssetId id;        // Also that of its main asset, if it has one.
  std::string path;  // In the project.
  Json settings;
  const StructInfo* settings_type = nullptr;  // Null if it can have none.
};

struct AssetProblem {
  std::string path;       // Of the source file, in the project.
  bool is_error = false;  // Otherwise a warning.
  std::string message;

  friend bool operator==(const AssetProblem&, const AssetProblem&) = default;
};

struct RefreshReport {
  std::vector<std::string> imported;  // Source files.
  // Assets that are new, gone, or have other content than before, sorted.
  std::vector<AssetId> changed;
  // All that exist now, also those that were already there before.
  std::vector<AssetProblem> problems;
};

// Source files are in "assets/", results in ".moengine/cache/", which can be
// deleted at any time. Only one pipeline may use a project at a time. Not
// thread-safe, except as described for Load and PrepareRefresh.
class AssetPipeline {
  struct Output {
    std::string key;
    AssetType type = AssetType::kMesh;
    ContentHash content;
  };
  // What is known about the last successful import of a source file.
  struct Record {
    ContentHash input;  // Everything but the dependencies.
    std::map<std::string, std::optional<ContentHash>> dependencies;
    std::vector<Output> outputs;
    std::vector<std::string> warnings;
  };
  struct Source {
    std::string path;
    AssetMeta meta;
    const Importer* importer = nullptr;
    Record record;
    // What the last import read or tried to read, also if it failed.
    std::vector<std::string> tried_files;
  };
  struct Asset {
    AssetInfo info;
    ContentHash content;
    AssetId source;
  };

 public:
  // The result of PrepareRefresh.
  class Prepared {
   private:
    friend class AssetPipeline;
    std::map<AssetId, Source> sources_;
    std::map<AssetId, Asset> assets_;
    RefreshReport report_;
    // Whether the ID of every source file is known, and so what it replaces.
    bool all_known_ = true;
  };

  // `files` is the project, and must outlive the pipeline.
  explicit AssetPipeline(const FileSystem& files) : files_(files) {}
  AssetPipeline(const AssetPipeline&) = delete;
  AssetPipeline& operator=(const AssetPipeline&) = delete;

  // Before the first Refresh. Names and extensions must be unique.
  void AddImporter(std::unique_ptr<Importer> importer);

  // Imports what is new or changed, and gives new source files an ID. If an
  // import fails, the previous result stays in use. Returns an error only if
  // the project cannot be read at all.
  StatusOr<RefreshReport> Refresh();

  // The two halves of Refresh. The first one does all the work and may run on
  // another thread while this one calls Find, List, Load and OutsideFiles.
  // Nothing they return changes until ApplyRefresh. Each result must be
  // applied, or dropped, before the next one is prepared.
  StatusOr<Prepared> PrepareRefresh();
  RefreshReport ApplyRefresh(Prepared prepared);

  // Null if there is no such asset. Valid until the next Refresh.
  const AssetInfo* Find(const AssetId& id) const;
  // Sorted by path.
  std::vector<const AssetInfo*> List() const;

  // By the ID of the file, or of any asset from it. Also finds files whose
  // import has failed. Nothing if there is none.
  std::optional<AssetSource> FindSource(const AssetId& id) const;
  // By path in the project.
  std::optional<AssetSource> FindSource(std::string_view path) const;
  // Paths of the source files that need this file, such as models with a
  // texture. Sorted.
  std::vector<std::string> UsersOf(std::string_view path) const;
  // Whether some importer reads files with this name.
  bool CanImport(std::string_view path) const {
    return FindImporter(path) != nullptr;
  }

  // The cooked file, for DecodeCookedFile. If the cache was damaged, the source
  // is imported again. May be called from any thread at any time, so also from
  // the jobs of a renderer.
  StatusOr<std::string> Load(const AssetId& id) const;

  // Files outside "assets/" that imports have used, or would have if they
  // existed.
  std::vector<std::string> OutsideFiles() const;

 private:
  struct KnownHash {
    FileStamp stamp;
    ContentHash hash;
  };

  static std::string RecordPath(const AssetId& id);
  static std::string ObjectPath(const ContentHash& content);

  const Importer* FindImporter(std::string_view path) const;
  StatusOr<AssetMeta> ReadOrCreateMeta(const std::string& path,
                                       const std::set<std::string>& all_files,
                                       std::map<AssetId, Source>& sources,
                                       RefreshReport& report) const;
  // Of the content of a file. Reads it only if it may have changed since the
  // last time. Nothing if it cannot be read.
  std::optional<ContentHash> HashOf(const std::string& path);
  static StatusOr<ContentHash> InputHash(const Source& source,
                                         const ContentHash& content);
  // Imports the source if needed. If that fails, the previous result, if any,
  // is still in `source.record`, and `has_record` says so.
  Status Update(const AssetId& id, Source& source, bool& has_record,
                RefreshReport& report);
  // Nothing if there is no usable record, in which case a new import helps.
  std::optional<Record> ReadRecord(const AssetId& id) const;
  Status WriteRecord(const AssetId& id, const Record& record) const;
  bool IsUpToDate(const Record& record, const ContentHash& input);
  bool HasAllObjects(const Record& record) const;
  // Adds what it reads to `tried_files`.
  StatusOr<Record> Import(const Source& source, std::string_view content,
                          const ContentHash& input,
                          std::vector<std::string>& tried_files) const;
  void RemoveUnusedCacheFiles() const;

  const FileSystem& files_;
  std::vector<std::unique_ptr<Importer>> importers_;
  // For Load, which other threads may call during ApplyRefresh.
  mutable std::shared_mutex mutex_;
  std::map<AssetId, Source> sources_;  // Only changed with mutex_ locked.
  std::map<AssetId, Asset> assets_;    // The same.
  // By path. Only for PrepareRefresh.
  std::map<std::string, KnownHash> known_hashes_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_ASSET_PIPELINE_H_
