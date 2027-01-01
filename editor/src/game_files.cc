#include "game_files.h"

#include <algorithm>
#include <cstddef>
#include <set>
#include <unordered_map>
#include <utility>

#include "asset_files.h"
#include "lua_strings.h"
#include "moengine/assets/cooked_file.h"
#include "moengine/core/json.h"
#include "moengine/core/uuid.h"

namespace moengine {
namespace {

constexpr std::string_view kSceneEnding = ".scene.json";

// What scripts may write instead of the whole path.
std::string WithoutEnding(const std::string& path) {
  const size_t name = path.rfind('/') + 1;  // 0 if there is none.
  return path.substr(0, path.find('.', name));
}

class Collector {
 public:
  explicit Collector(const ProjectFiles& files) : files_(files) {
    for (const std::string& scene : files.scenes) {
      const std::string short_path =
          scene.substr(0, scene.size() - kSceneEnding.size());
      paths_.insert({scene, scene});
      paths_.insert({short_path, scene});
    }
    for (const AssetInfo& asset : files.assets) {
      assets_.emplace(asset.id, &asset);
      const std::string key = KeyOf(asset);
      paths_.insert({asset.path, key});
      if (asset.path.find('#') == std::string::npos) {
        paths_.insert({WithoutEnding(asset.path), key});
      }
    }
  }

  // Returns whether there are any.
  bool AddBelow(std::string path) {
    while (path.ends_with('/')) path.pop_back();
    bool has_any = false;
    for (const auto& [name, key] : paths_) {
      if (name == path || name.starts_with(path + '/') ||
          name.starts_with(path + '#')) {
        Need(key);
        has_any = true;
      }
    }
    return has_any;
  }

  // A string in a script.
  void AddText(std::string text) {
    if (AddPath(text)) return;
    // require("scripts.player")
    std::string module = text;
    std::ranges::replace(module, '.', '/');
    if (AddPath(module)) return;
    // string.format("audio/step%d.wav", number)
    text.resize(std::min(text.find('%'), text.size()));
    // Words are too often the beginning of a path by accident.
    if (text.find('/') == std::string::npos) return;
    for (auto it = paths_.lower_bound(text);
         it != paths_.end() && it->first.starts_with(text); ++it) {
      Need(it->second);
    }
  }

  // Follows everything.
  Status Run() {
    while (!open_.empty()) {
      const std::string key = std::move(open_.back());
      open_.pop_back();
      MO_RETURN_IF_ERROR(Visit(key));
    }
    return OkStatus();
  }

  GameFiles Result() && {
    for (const std::string& scene : files_.scenes) {
      if (!needed_.contains(scene)) result_.left_out.push_back(scene);
    }
    for (const AssetInfo& asset : files_.assets) {
      if (needed_.contains(KeyOf(asset))) {
        result_.assets.push_back({.id = asset.id, .path = asset.path});
      } else {
        result_.left_out.push_back(asset.path);
      }
    }
    std::ranges::sort(result_.assets, {}, &AssetRef::path);
    std::ranges::sort(result_.left_out);
    return std::move(result_);
  }

  void NotFound(const std::string& path) { result_.not_found.push_back(path); }

 private:
  // Scenes are known by their path, and assets by their ID.
  static std::string KeyOf(const AssetInfo& asset) {
    return asset.id.ToString();
  }

  void Need(const std::string& key) {
    if (needed_.insert(key).second) open_.push_back(key);
  }

  bool AddPath(const std::string& path) {
    const auto [begin, end] = paths_.equal_range(path);
    for (auto it = begin; it != end; ++it) Need(it->second);
    return begin != end;
  }

  Status Visit(const std::string& key) {
    const StatusOr<AssetId> id = AssetId::Parse(key);
    if (!id.ok()) {
      MO_ASSIGN_OR_RETURN(const std::string text, files_.read_scene(key));
      MO_RETURN_IF_ERROR(AddJsonText(text).WithContext(key));
      result_.scenes.emplace(key, text);
      return OkStatus();
    }
    const AssetInfo& asset = *assets_.at(*id);
    const bool is_json =
        asset.type == AssetType::kPrefab || asset.type == AssetType::kMaterial;
    if (!is_json && asset.type != AssetType::kScript) return OkStatus();
    const auto visit = [&]() -> Status {
      MO_ASSIGN_OR_RETURN(const std::string file, files_.load_asset(*id));
      MO_ASSIGN_OR_RETURN(const std::string_view text,
                          DecodeCookedFile(file, asset.type, /*version=*/1));
      if (is_json) return AddJsonText(text);
      for (std::string& string : LuaStrings(text)) AddText(std::move(string));
      return OkStatus();
    };
    return visit().WithContext(asset.path);
  }

  // Components can have references in any place. Properties of scripts can also
  // be paths.
  void AddJson(const Json& json) {
    if (json.is_string()) {
      const auto& text = json.get_ref<const std::string&>();
      const StatusOr<AssetId> id = AssetId::Parse(text);
      if (id.ok()) {
        if (assets_.contains(*id)) Need(id->ToString());
      } else {
        AddText(text);
      }
      return;
    }
    // Other values would be their own and only element.
    if (!json.is_structured()) return;
    // The path in a reference is where the asset was at that time, and may
    // belong to another one today.
    const bool is_reference = json.is_object() && json.contains("id") &&
                              json.contains("path") && json.size() == 2;
    if (is_reference) {
      AddJson(json["id"]);
      return;
    }
    for (const Json& element : json) AddJson(element);
  }
  Status AddJsonText(std::string_view text) {
    MO_ASSIGN_OR_RETURN(const Json json, ParseJson(text));
    AddJson(json);
    return OkStatus();
  }

  const ProjectFiles& files_;
  std::unordered_map<AssetId, const AssetInfo*> assets_;
  std::multimap<std::string, std::string> paths_;  // All names of a key.
  std::set<std::string> needed_;
  std::vector<std::string> open_;
  GameFiles result_;
};

}  // namespace

StatusOr<GameFiles> CollectGameFiles(const ProjectFiles& files,
                                     const ProjectSettings& settings) {
  Collector collector(files);
  if (!collector.AddBelow(settings.start_scene)) {
    return Status(StatusCode::kFailedPrecondition,
                  "the project has no start scene");
  }
  for (const std::string& path : settings.exporting.always_include) {
    if (!collector.AddBelow(path)) collector.NotFound(path);
  }
  MO_RETURN_IF_ERROR(collector.Run());
  GameFiles result = std::move(collector).Result();
  // The exported game has the icon, although not as an asset.
  std::erase_if(result.left_out, [&](const std::string& path) {
    return std::string(kAssetsDirectory) + path == settings.exporting.icon;
  });
  return result;
}

}  // namespace moengine
