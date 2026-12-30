// Changes to the files of assets that commands make.

#ifndef MOENGINE_EDITOR_SRC_ASSET_FILES_H_
#define MOENGINE_EDITOR_SRC_ASSET_FILES_H_

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/status.h"
#include "moengine/editor/asset_pipeline.h"
#include "moengine/editor/editor_session.h"
#include "moengine/editor/project.h"
#include "moengine/reflect/references.h"

namespace moengine {

inline constexpr std::string_view kAssetsDirectory = "assets/";
inline constexpr std::string_view kMetaEnding = ".meta";

// Where a file of the assets is in the project. `path` may begin with "assets/"
// or leave that out. Refuses hidden files and those that end with .meta.
StatusOr<std::string> AssetFilePath(std::string_view path);

// Finds an asset by its ID or path, such as "models/crate.glb#mesh/Crate".
StatusOr<AssetRef> FindAsset(const Project& project, std::string_view text);

// The main asset that was made from the file at `path` in the project, or its
// first one.
StatusOr<AssetRef> AssetFromFile(const Project& project, std::string_view path);

// Changes files, but takes everything back if that breaks an asset.
class AssetFileChange {
 public:
  // Refreshes the assets, to know which problems there were before. The
  // arguments must outlive the change.
  static StatusOr<AssetFileChange> Begin(EditorSession& session,
                                         const Project& project);

  // Paths in the project. If one fails, call Revert.
  Status Write(const std::string& path, std::string_view content);
  Status Remove(const std::string& path);

  // Imports what has changed. If an asset has a new error, or a file that was
  // written has any, takes everything back and returns what is wrong.
  Status Finish();

  // Puts all files back, also after Finish.
  void Revert();

 private:
  AssetFileChange(EditorSession& session, const Project& project)
      : session_(session),
        project_(project),
        known_problems_(project.problems()) {}

  // Keeps what is there now, unless that has been done before.
  Status Remember(const std::string& path);

  EditorSession& session_;
  const Project& project_;
  std::vector<AssetProblem> known_problems_;
  // By path. Nothing for files that did not exist.
  std::map<std::string, std::optional<std::string>> before_;
};

// Runs `change`, which gets the AssetFileChange, and finishes it.
template <typename Function>
Status ChangeAssetFiles(EditorSession& session, const Project& project,
                        const Function& change) {
  MO_ASSIGN_OR_RETURN(AssetFileChange files,
                      AssetFileChange::Begin(session, project));
  Status status = change(files);
  if (!status.ok()) {
    files.Revert();
    return status;
  }
  return files.Finish();
}

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_ASSET_FILES_H_
