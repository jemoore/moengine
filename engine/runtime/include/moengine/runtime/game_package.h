// What a package has to contain to be a game.

#ifndef MOENGINE_RUNTIME_GAME_PACKAGE_H_
#define MOENGINE_RUNTIME_GAME_PACKAGE_H_

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/assets/package.h"
#include "moengine/assets/texture.h"
#include "moengine/core/status.h"
#include "moengine/reflect/references.h"
#include "moengine/runtime/project_settings.h"

namespace moengine {

// The name of its file, beside the player.
inline constexpr const char* kGamePackageName = "game.mopak";

class GamePackageWriter {
 public:
  // See PackageWriter::Create.
  static StatusOr<std::unique_ptr<GamePackageWriter>> Create(
      const std::filesystem::path& path);

  // `path` is what scripts call it, such as "scenes/main.scene.json".
  Status AddScene(const std::string& path, std::string_view text);
  // `file` is a cooked file.
  Status AddAsset(const AssetRef& asset, const PackedContent& file);
  // For the window. `file` is a cooked texture, whose levels are the sizes.
  Status AddIcon(std::string_view file);
  // Call this once, at the end.
  Status Finish(const ProjectSettings& settings);

 private:
  explicit GamePackageWriter(std::unique_ptr<PackageWriter> writer)
      : writer_(std::move(writer)) {}

  const std::unique_ptr<PackageWriter> writer_;
  std::vector<AssetRef> assets_;
};

class GamePackage {
 public:
  static StatusOr<std::unique_ptr<GamePackage>> Open(
      const std::filesystem::path& path);

  const ProjectSettings& settings() const { return settings_; }
  // For AssetStore::SetAssets.
  const std::vector<AssetRef>& assets() const { return assets_; }

  // These may be called from any thread.
  StatusOr<std::string> ReadScene(std::string_view path) const;
  StatusOr<std::string> ReadAsset(const AssetId& id) const;
  // kNotFound if the game has none.
  StatusOr<Texture> ReadIcon() const;

 private:
  explicit GamePackage(std::unique_ptr<Package> package)
      : package_(std::move(package)) {}

  const std::unique_ptr<Package> package_;
  ProjectSettings settings_;
  std::vector<AssetRef> assets_;
};

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_GAME_PACKAGE_H_
