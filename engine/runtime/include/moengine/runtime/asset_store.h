// Finds the assets of a game by path, and loads their files.

#ifndef MOENGINE_RUNTIME_ASSET_STORE_H_
#define MOENGINE_RUNTIME_ASSET_STORE_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "moengine/core/job_system.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/reflect/references.h"

namespace moengine {

// The game asks for all its assets here, whether they come from an editor's
// cache or from an exported package. Not thread-safe, except for Load.
class AssetStore {
 public:
  // Returns a cooked file. Must be safe to call from any thread.
  using Reader = std::function<StatusOr<std::string>(const AssetId&)>;

  // `logger` and `jobs` must outlive this. Without `jobs`, everything is done
  // on the calling thread.
  AssetStore(Logger& logger, JobSystem* jobs, Reader reader);
  // Waits for what is being preloaded.
  ~AssetStore();
  AssetStore(const AssetStore&) = delete;
  AssetStore& operator=(const AssetStore&) = delete;

  // What Find can find. Paths are relative to the assets directory, such as
  // "prefabs/explosion.prefab.json", or "crate.glb#mesh/Crate" for an asset
  // within a file.
  void SetAssets(const std::vector<AssetRef>& assets);

  // The ending of the file may be left out if only one file is meant. Fails
  // with kNotFound if there is none.
  StatusOr<AssetRef> Find(std::string_view path) const;
  // For messages. The ID as text if the asset is not known.
  std::string PathOf(const AssetId& id) const;

  StatusOr<std::string> Load(const AssetId& id) const;

  // Loads files, and those that they refer to, so that Load need not wait for
  // the disk. They stay in memory for this scene and the next one. Problems
  // are only logged.
  // `done` is called by a later Update.
  void Preload(const std::vector<AssetRef>& assets, std::function<void()> done);
  // Once per frame. Calls `done` in the order of the calls to Preload. With
  // `wait`, all are done, so that a game goes on the same way in each run.
  void Update(bool wait);
  // Lets go of one file, after it has changed.
  void Drop(const AssetId& id);
  // Lets go of what was preloaded before the last call, and does not call
  // `done` any more.
  void SceneChanged();

 private:
  struct Request {
    std::vector<JobSystem::Handle> jobs;
    std::function<void()> done;
  };

  struct Preloaded {
    std::shared_ptr<const std::string> file;  // Null while a thread loads it.
    int scene = 0;                            // Which one asked for it.
    uint64_t ticket = 0;                      // Of the job that loads it.
  };

  void LoadWithReferences(const AssetRef& asset);
  bool IsDone(const Request& request) const;

  Logger& logger_;
  JobSystem* const jobs_;
  const Reader reader_;
  std::map<std::string, AssetRef, std::less<>> by_path_;
  std::multimap<std::string, AssetRef, std::less<>> by_short_path_;
  std::unordered_map<AssetId, std::string> paths_;

  std::vector<Request> requests_;
  std::vector<JobSystem::Handle> forgotten_;  // Still running, perhaps.

  mutable std::mutex mutex_;
  // Guarded by mutex_.
  std::unordered_map<AssetId, Preloaded> preloaded_;
  int scene_ = 0;
  uint64_t last_ticket_ = 0;
};

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_ASSET_STORE_H_
