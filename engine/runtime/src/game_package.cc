#include "moengine/runtime/game_package.h"

#include <format>
#include <utility>

#include "moengine/core/json.h"
#include "moengine/reflect/fields.h"

namespace moengine {
namespace {

// Files in the package. Scenes are below another directory, so that no path of
// a scene can be that of something else.
constexpr const char* kSettings = "project.json";
constexpr const char* kAssetList = "assets.json";
constexpr const char* kIcon = "icon";

std::string SceneName(std::string_view path) {
  return std::format("files/{}", path);
}
std::string AssetName(const AssetId& id) {
  return std::format("assets/{}", id.ToString());
}

StatusOr<std::vector<AssetRef>> ReadAssetList(std::string_view text) {
  MO_ASSIGN_OR_RETURN(const Json json, ParseJson(text));
  if (!json.is_array()) {
    return Status(StatusCode::kDataLoss, "it must be a list");
  }
  std::vector<AssetRef> assets;
  for (const Json& entry : json) {
    MO_ASSIGN_OR_RETURN(AssetRef asset, AssetRefFromJson(entry));
    assets.push_back(std::move(asset));
  }
  return assets;
}

}  // namespace

StatusOr<std::unique_ptr<GamePackageWriter>> GamePackageWriter::Create(
    const std::filesystem::path& path) {
  MO_ASSIGN_OR_RETURN(std::unique_ptr<PackageWriter> writer,
                      PackageWriter::Create(path));
  return std::unique_ptr<GamePackageWriter>(
      new GamePackageWriter(std::move(writer)));
}

Status GamePackageWriter::AddScene(const std::string& path,
                                   std::string_view text) {
  return writer_->Add(SceneName(path), text);
}

Status GamePackageWriter::AddAsset(const AssetRef& asset,
                                   const PackedContent& file) {
  MO_RETURN_IF_ERROR(
      writer_->Add(AssetName(asset.id), file).WithContext(asset.path));
  assets_.push_back(asset);
  return OkStatus();
}

Status GamePackageWriter::AddIcon(std::string_view file) {
  return writer_->Add(kIcon, file);
}

Status GamePackageWriter::Finish(const ProjectSettings& settings) {
  MO_ASSIGN_OR_RETURN(const std::string settings_text,
                      WriteProjectSettings(settings));
  MO_RETURN_IF_ERROR(writer_->Add(kSettings, settings_text));
  Json list = Json::array();
  for (const AssetRef& asset : assets_) list.push_back(AssetRefToJson(asset));
  MO_ASSIGN_OR_RETURN(const std::string list_text,
                      WriteJson(list, JsonStyle::kCompact));
  MO_RETURN_IF_ERROR(writer_->Add(kAssetList, list_text));
  return writer_->Finish();
}

StatusOr<std::unique_ptr<GamePackage>> GamePackage::Open(
    const std::filesystem::path& path) {
  MO_ASSIGN_OR_RETURN(std::unique_ptr<Package> files, Package::Open(path));
  std::unique_ptr<GamePackage> package(new GamePackage(std::move(files)));

  MO_ASSIGN_OR_RETURN(const std::string settings_text,
                      package->package_->Read(kSettings));
  StatusOr<ProjectSettings> settings = ReadProjectSettings(settings_text);
  if (!settings.ok()) return settings.status().WithContext(kSettings);
  package->settings_ = *std::move(settings);

  MO_ASSIGN_OR_RETURN(const std::string list_text,
                      package->package_->Read(kAssetList));
  StatusOr<std::vector<AssetRef>> assets = ReadAssetList(list_text);
  if (!assets.ok()) return assets.status().WithContext(kAssetList);
  package->assets_ = *std::move(assets);
  return package;
}

StatusOr<std::string> GamePackage::ReadScene(std::string_view path) const {
  const std::string name = SceneName(path);
  if (!package_->files().contains(name)) {
    return Status(StatusCode::kNotFound, "the game has no such scene");
  }
  return package_->Read(name);
}

StatusOr<std::string> GamePackage::ReadAsset(const AssetId& id) const {
  return package_->Read(AssetName(id));
}

StatusOr<Texture> GamePackage::ReadIcon() const {
  MO_ASSIGN_OR_RETURN(const std::string file, package_->Read(kIcon));
  StatusOr<Texture> icon = DecodeTexture(file);
  if (!icon.ok()) return icon.status().WithContext(kIcon);
  if (icon->width != icon->height ||
      icon->format != TextureFormat::kRgba8Srgb) {
    return Status(StatusCode::kDataLoss, "the icon has the wrong format");
  }
  return icon;
}

}  // namespace moengine
