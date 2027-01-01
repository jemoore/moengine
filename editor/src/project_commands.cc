#include "project_commands.h"

#include <algorithm>
#include <cctype>
#include <memory>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "asset_files.h"
#include "moengine/assets/cooked_file.h"
#include "moengine/assets/material.h"
#include "moengine/core/file_system.h"
#include "moengine/core/json.h"
#include "moengine/core/math.h"
#include "moengine/editor/editor_session.h"
#include "moengine/reflect/fields.h"
#include "moengine/renderer/components.h"
#include "moengine/runtime/project_settings.h"
#include "moengine/scene/components.h"
#include "moengine/scene/scene_file.h"

namespace moengine {
namespace {

constexpr const char* kFirstScene = "scenes/main.scene.json";

struct SettingsResult {
  Json settings = Json::object();
};
struct SettingsRequest {
  Json settings = Json::object();
};

StatusOr<Json> SettingsJson(const Project& project) {
  MO_ASSIGN_OR_RETURN(const std::string text,
                      WriteProjectSettings(project.settings()));
  return ParseJson(text);
}

StatusOr<SettingsResult> SetSettings(Project& project,
                                     const SettingsRequest& request) {
  MO_ASSIGN_OR_RETURN(Json json, SettingsJson(project));
  json.merge_patch(request.settings);
  MO_ASSIGN_OR_RETURN(const std::string text,
                      WriteJson(json, JsonStyle::kCompact));
  MO_ASSIGN_OR_RETURN(ProjectSettings settings, ReadProjectSettings(text));
  MO_RETURN_IF_ERROR(project.SetSettings(std::move(settings)));
  SettingsResult result;
  MO_ASSIGN_OR_RETURN(result.settings, SettingsJson(project));
  return result;
}

// ---- Validation ------------------------------------------------------------

std::string LowerCase(std::string text) {
  std::ranges::transform(text, text.begin(), [](char c) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  });
  return text;
}

class Validator {
 public:
  Validator(const Project& project, EditorSession& session,
            const TypeRegistry& types)
      : project_(project), session_(session), types_(types) {}

  StatusOr<Validation> Run() {
    MO_RETURN_IF_ERROR(session_.RefreshAssets());
    for (const AssetProblem& problem : project_.problems()) {
      Add(problem.path, problem.is_error, problem.message);
    }
    MO_ASSIGN_OR_RETURN(const std::vector<std::string> scenes,
                        project_.ListScenes());
    for (const std::string& path : scenes) CheckScene(path);
    CheckStartScene(scenes);
    CheckIcon();
    for (const AssetInfo* const asset : project_.assets().List()) {
      if (asset->type == AssetType::kPrefab) CheckPrefab(*asset);
      if (asset->type == AssetType::kMaterial) CheckMaterial(*asset);
    }
    result_.is_valid =
        std::ranges::none_of(result_.issues, &ProjectIssue::is_error);
    return std::move(result_);
  }

 private:
  void Add(std::string file, bool is_error, std::string message) {
    result_.issues.push_back({.file = std::move(file),
                              .is_error = is_error,
                              .message = std::move(message)});
  }

  void CheckStartScene(const std::vector<std::string>& scenes) {
    const std::string& start = project_.settings().start_scene;
    if (start.empty()) {
      Add("project.json", true, "\"start_scene\" is missing");
    } else if (std::ranges::find(scenes, start) == scenes.end()) {
      Add("project.json", true,
          "the start scene \"" + start + "\" does not exist");
    }
  }

  void CheckIcon() {
    const std::string& icon = project_.settings().exporting.icon;
    if (icon.empty()) return;
    const auto exists = [&](const std::string& path) {
      const StatusOr<bool> found = project_.files().Exists(path);
      return found.ok() && *found;
    };
    if (exists(icon)) return;
    const std::string asset = std::string(kAssetsDirectory) + icon;
    Add("project.json", true,
        "the icon \"" + icon + "\" does not exist" +
            (exists(asset) ? "; did you mean \"" + asset + "\"?" : ""));
  }

  void CheckScene(const std::string& path) {
    const auto load = [&]() -> StatusOr<LoadedScene> {
      MO_ASSIGN_OR_RETURN(const std::string text,
                          project_.files().ReadFile(path));
      return ParseScene(session_.components(), text, &session_.prefabs());
    };
    const StatusOr<LoadedScene> loaded = load();
    if (!loaded.ok()) {
      Add(path, true, loaded.status().ToString());
      return;
    }
    for (const std::string& warning : loaded->warnings) {
      Add(path, false, warning);
    }
    CheckEntities(path, *loaded->scene);
    bool has_camera = false;
    loaded->scene->ForEach<Camera>(
        [&](Entity, const Camera&) { has_camera = true; });
    if (!has_camera) {
      Add(path, false, "has no camera, so it shows nothing by itself");
    }
  }

  void CheckPrefab(const AssetInfo& asset) {
    const std::string path = std::string(kAssetsDirectory) + asset.path;
    const StatusOr<std::shared_ptr<const Prefab>> prefab =
        session_.prefabs().Load({.id = asset.id, .path = asset.path});
    if (!prefab.ok()) {
      Add(path, true, prefab.status().ToString());
      return;
    }
    for (const std::string& warning : (*prefab)->warnings) {
      Add(path, false, warning);
    }
    CheckEntities(path, *(*prefab)->scene);
  }

  void CheckMaterial(const AssetInfo& asset) {
    const auto load = [&]() -> StatusOr<Material> {
      MO_ASSIGN_OR_RETURN(const std::string file,
                          project_.assets().Load(asset.id));
      return DecodeMaterial(types_, file);
    };
    const StatusOr<Material> material = load();
    const std::string path = std::string(kAssetsDirectory) + asset.path;
    if (!material.ok()) {
      Add(path, true, material.status().ToString());
      return;
    }
    CheckAssets(path, "the material", *types_.Find<Material>(), &*material);
  }

  void CheckEntities(const std::string& path, const Scene& scene) {
    for (const Entity entity : scene.InOrder()) {
      const std::string& name = scene.TryGet<Name>(entity)->name;
      for (const auto& [type_name, type] :
           scene.components().types().components()) {
        const void* const component = scene.TryGetRaw(entity, *type);
        if (!component) continue;
        std::string where = "\"";
        where.append(name).append("\": ").append(type_name);
        CheckAssets(path, where, *type, component);
      }
    }
  }

  void CheckAssets(const std::string& path, const std::string& where,
                   const StructInfo& type, const void* object) {
    VisitAssetRefs(
        type, object, [&](const AssetRef& asset, const std::string& expected) {
          const AssetInfo* const found = project_.assets().Find(asset.id);
          if (!found) {
            Add(path, true,
                where + " uses an asset that does not exist: " +
                    (asset.path.empty() ? asset.id.ToString() : asset.path));
            return;
          }
          const std::string_view actual = AssetTypeName(found->type);
          if (!expected.empty() && LowerCase(expected) != actual) {
            Add(path, true,
                where + " needs an asset of the type " + LowerCase(expected) +
                    ", but \"" + found->path + "\" has the type " +
                    std::string(actual));
          }
        });
  }

  const Project& project_;
  EditorSession& session_;
  const TypeRegistry& types_;
  Validation result_;
};

}  // namespace

StatusOr<Validation> ValidateProject(const Project& project,
                                     EditorSession& session,
                                     const TypeRegistry& types) {
  return Validator(project, session, types).Run();
}

Status WriteNewProject(const std::filesystem::path& directory,
                       const std::string& name,
                       const ComponentRegistry& components) {
  std::error_code error;
  if (std::filesystem::exists(directory, error) &&
      !std::filesystem::is_empty(directory, error)) {
    return Status(StatusCode::kAlreadyExists, "the directory is not empty");
  }
  ProjectSettings settings;
  settings.name = name;
  settings.start_scene = kFirstScene;
  MO_ASSIGN_OR_RETURN(const std::string text, WriteProjectSettings(settings));
  // Such as an empty name.
  MO_RETURN_IF_ERROR(ReadProjectSettings(text).status());

  Scene scene(components);
  const Entity camera = scene.Create("camera");
  scene.Set(camera, Transform{.position = Vec3(0, 2, 8)});
  scene.Set(camera, Camera{});
  const Entity sun = scene.Create("sun");
  scene.Set(sun,
            Transform{.rotation = glm::quat(glm::radians(Vec3(-50, 30, 0)))});
  scene.Set(sun, DirectionalLight{});
  scene.Set(scene.Create("sky"), Environment{});
  MO_ASSIGN_OR_RETURN(const std::string scene_text, WriteScene(scene));

  std::filesystem::create_directories(directory, error);
  if (error) {
    return Status(StatusCode::kUnavailable,
                  "cannot create the directory: " + error.message());
  }
  MO_ASSIGN_OR_RETURN(const FileSystem files, FileSystem::Open(directory));
  MO_RETURN_IF_ERROR(files.WriteFile(kFirstScene, scene_text));
  MO_RETURN_IF_ERROR(files.WriteFile(".gitignore", ".moengine/\n/export/\n"));
  // Last, because this is what makes it a project.
  return files.WriteFile("project.json", text);
}

void RegisterSettingsCommands(CommandRegistry& registry,
                              const std::unique_ptr<Project>& project) {
  TypeRegistry& types = registry.types();
  types.Struct<SettingsResult>("SettingsResult")
      .Field("settings", &SettingsResult::settings)
      .Doc("What project.json contains.");
  types.Struct<SettingsRequest>("SettingsRequest")
      .Field("settings", &SettingsRequest::settings)
      .Doc(
          "Only what changes, in the form of project.get_settings. Null "
          "removes something. Lists are replaced as a whole. For example "
          "{\"input\": {\"actions\": {\"jump\": [\"Space\", \"GamepadA\"]}, "
          "\"axes\": {\"move_x\": {\"negative\": [\"A\"], \"positive\": "
          "[\"D\"], \"analog\": [\"GamepadLeftX\"]}}}, \"physics\": "
          "{\"layers\": [\"player\", \"enemy\"]}}.")
      .Required();
  types.Struct<ProjectIssue>("ProjectIssue")
      .Field("file", &ProjectIssue::file)
      .Field("is_error", &ProjectIssue::is_error)
      .Doc("Something will not work. Otherwise only a warning.")
      .Field("message", &ProjectIssue::message);
  types.Struct<Validation>("Validation")
      .Field("is_valid", &Validation::is_valid)
      .Doc("Whether there are no errors.")
      .Field("issues", &Validation::issues);

  registry.Add<NoParameters, SettingsResult>(
      "project.get_settings", CommandKind::kRead,
      "Returns the settings: name, start scene, input and physics.",
      [&project](const EditorSession&,
                 const NoParameters&) -> StatusOr<SettingsResult> {
        SettingsResult result;
        MO_ASSIGN_OR_RETURN(result.settings, SettingsJson(*project));
        return result;
      });
  registry.Add<SettingsRequest, SettingsResult>(
      "project.set_settings", CommandKind::kAction,
      "Changes settings, such as which keys mean what. A running game keeps "
      "those that it has.",
      [&project](const EditorSession&, const SettingsRequest& request) {
        return SetSettings(*project, request);
      });
  registry.Add<NoParameters, Validation>(
      "project.validate", CommandKind::kRead,
      "Looks for mistakes in all files, such as references to assets that do "
      "not exist. Reads scenes as they were saved.",
      [&project, &types](EditorSession& session, const NoParameters&) {
        return ValidateProject(*project, session, types);
      });
}

}  // namespace moengine
