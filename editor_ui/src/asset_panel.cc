#include "asset_panel.h"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <format>
#include <string_view>
#include <utility>

#include "moengine/assets/mesh.h"
#include "moengine/editor/editor.h"
#include "moengine/editor/made_files.h"
#include "moengine/editor/project.h"
#include "moengine/reflect/fields.h"
#include "moengine/renderer/render_scene.h"

namespace moengine {
namespace {

constexpr std::string_view kAssets = "assets/";
constexpr std::array kTypes = {AssetType::kMesh,        AssetType::kTexture,
                               AssetType::kEnvironment, AssetType::kMaterial,
                               AssetType::kPrefab,      AssetType::kScript,
                               AssetType::kAudio,       AssetType::kFont};

// Where files with an ending belong, by convention.
std::string_view DirectoryFor(std::string_view ending) {
  if (ending == ".gltf" || ending == ".glb") return "models/";
  if (ending == ".png" || ending == ".jpg" || ending == ".jpeg") {
    return "textures/";
  }
  if (ending == ".hdr") return "environments/";
  if (ending == ".wav" || ending == ".ogg" || ending == ".mp3" ||
      ending == ".flac") {
    return "audio/";
  }
  if (ending == ".ttf" || ending == ".otf") return "fonts/";
  return "";
}

// Everything that a structure has, with the defaults for what is missing.
Json WithDefaults(const StructInfo& type, const Json& fields) {
  const StructInfo::Object object = type.make();
  if (!SetFields(type, fields, object.get()).ok()) return Json::object();
  StatusOr<Json> all = GetFields(type, object.get(), FieldSelection::kAll);
  return all.ok() ? *std::move(all) : Json::object();
}

RenderCamera CameraOf(const Vec3& target, float distance) {
  const Vec3 forward = glm::normalize(Vec3(-0.6f, -0.45f, -0.8f));
  RenderCamera camera;
  camera.view_from_world = glm::inverse(ComposeTrs(
      {.position = target - forward * distance,
       .rotation =
           LookRotation(forward, kWorldUp).value_or(glm::identity<Quat>())}));
  camera.settings.near_plane = std::max(distance / 100, 0.0001f);
  return camera;
}

}  // namespace

void AssetPanel::Import(UiContext& context, const std::string& file) {
  const size_t slash = file.find_last_of('/');
  const std::string name =
      slash == std::string::npos ? file : file.substr(slash + 1);
  const size_t dot = name.find_last_of('.');
  std::string ending = dot == std::string::npos ? "" : name.substr(dot);
  std::ranges::transform(ending, ending.begin(), [](char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
  });
  context.commands.Post(
      "asset.import",
      {{"from", file}, {"path", std::string(DirectoryFor(ending)) + name}});
}

void AssetPanel::Select(const AssetId& id) {
  selected_ = id;
  bounds_.reset();
  fields_ = nullptr;
  edited_ = nullptr;
  path_.clear();
}

void AssetPanel::Create(UiContext& context, const Project& project,
                        const MadeFileKind& kind) {
  std::string path;
  // The first name that is free.
  for (int i = 1; path.empty(); ++i) {
    path = std::format("{}{}_{}{}", kind.directory, kind.noun, i, kind.ending);
    if (project.assets().FindSource(std::string(kAssets) + path)) path.clear();
  }
  Json request = {{"path", std::move(path)}};
  // Something to begin with, since silence is not allowed.
  if (kind.noun == "sound") {
    request["sound"] = {{"tones", Json::array({Json::object()})}};
  }
  context.commands.Post(
      std::string(kind.create), std::move(request), [this](const Json& result) {
        const auto id = AssetId::Parse(
            result["assets"][0]["asset"]["id"].get<std::string>());
        if (id.ok()) Select(*id);
      });
}

void AssetPanel::Draw(UiContext& context, ImGuiHost& host) {
  if (!ImGui::Begin("Assets")) {
    ImGui::End();
    return;
  }
  const Project* const project = context.editor.project();
  if (!project) {
    ImGui::TextDisabled("No project is open.");
    ImGui::End();
    return;
  }
  if (!selected_.is_nil() && !project->assets().Find(selected_)) {
    Select(AssetId());
  }
  for (const MadeFileKind& kind : MadeFileKinds()) {
    if (ImGui::Button(std::format("New {}", kind.noun).c_str())) {
      Create(context, *project, kind);
    }
    ImGui::SameLine();
  }
  ImGui::SetNextItemWidth(8 * ImGui::GetFontSize());
  if (ImGui::BeginCombo(
          "##type",
          type_ ? std::string(AssetTypeName(*type_)).c_str() : "All types")) {
    if (ImGui::Selectable("All types", !type_)) type_.reset();
    for (const AssetType type : kTypes) {
      const std::string name(AssetTypeName(type));
      if (ImGui::Selectable(name.c_str(), type_ == type)) type_ = type;
    }
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  ImGui::SetNextItemWidth(-FLT_MIN);
  ImGui::InputTextWithHint("##search", "Search, or drop files on the window",
                           &search_);
  const float width = ImGui::GetContentRegionAvail().x;
  if (ImGui::BeginChild("list", ImVec2(width * 0.5f, 0))) {
    DrawList(context, host);
  }
  ImGui::EndChild();
  ImGui::SameLine();
  if (ImGui::BeginChild("details")) DrawDetails(context, host);
  ImGui::EndChild();
  ImGui::End();
}

void AssetPanel::DrawList(UiContext& context, ImGuiHost& host) {
  const Project& project = *context.editor.project();
  std::vector<const AssetInfo*> assets;
  for (const AssetInfo* const asset : project.assets().List()) {
    if (type_ && asset->type != *type_) continue;
    if (ContainsIgnoringCase(asset->path, search_)) assets.push_back(asset);
  }
  for (const AssetProblem& problem : project.problems()) {
    const ImVec4 color =
        problem.is_error ? ImVec4(1, 0.4f, 0.4f, 1) : ImVec4(1, 0.75f, 0.3f, 1);
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextWrapped("%s: %s", problem.path.c_str(), problem.message.c_str());
    ImGui::PopStyleColor();
  }
  if (assets.empty()) ImGui::TextDisabled("There are none.");
  const float size = ImGui::GetTextLineHeight();
  ImGuiListClipper clipper;
  clipper.Begin(static_cast<int>(assets.size()));
  while (clipper.Step()) {
    for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
      const AssetInfo& asset = *assets[static_cast<size_t>(i)];
      const std::string id = asset.id.ToString();
      ImGui::PushID(id.c_str());
      if (asset.type == AssetType::kTexture) {
        ImGui::Image(host.Texture(asset.id), ImVec2(size, size));
      } else {
        ImGui::Dummy(ImVec2(size, size));
      }
      ImGui::SameLine();
      if (ImGui::Selectable(asset.path.c_str(), asset.id == selected_)) {
        // The click also ended typing in a field, which is not saved yet.
        const std::optional<AssetSource> source =
            project.assets().FindSource(selected_);
        if (source) {
          if (const auto* const kind = FindMadeFileKind(source->path)) {
            PostChanges(context, source->id, kind);
          }
        }
        Select(asset.id);
      }
      if (ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload(kAssetPayload, id.data(), id.size());
        ImGui::TextUnformatted(asset.path.c_str());
        ImGui::EndDragDropSource();
      }
      ImGui::PopID();
    }
  }
}

void AssetPanel::DrawDetails(UiContext& context, ImGuiHost& host) {
  const Project& project = *context.editor.project();
  const AssetInfo* const asset = project.assets().Find(selected_);
  if (!asset) {
    ImGui::TextDisabled("Drag an asset into the scene or to a field.");
    return;
  }
  // Next to each other, because this panel is low and wide.
  DrawPreview(project, *asset, host);
  ImGui::BeginGroup();
  ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
  DrawFile(context, *asset);
  if (const std::optional<AssetSource> source =
          project.assets().FindSource(asset->id)) {
    DrawFields(context, project, *source);
  }
  ImGui::PopItemWidth();
  ImGui::EndGroup();
}

void AssetPanel::DrawPreview(const Project& project, const AssetInfo& asset,
                             ImGuiHost& host) {
  const float size = 9 * ImGui::GetFontSize();
  const auto view = [&](RenderScene scene) {
    const auto pixels = static_cast<uint32_t>(size);
    return host.View(
        {.scene = std::move(scene), .width = pixels, .height = pixels});
  };
  if (asset.type == AssetType::kTexture) {
    ImGui::Image(host.Texture(asset.id), ImVec2(size, size));
  } else if (asset.type == AssetType::kEnvironment) {
    RenderScene scene;
    scene.camera = CameraOf(Vec3(0), 1);
    scene.environment.hdri = {.id = asset.id, .path = asset.path};
    ImGui::Image(view(std::move(scene)), ImVec2(size, size));
  } else if (asset.type == AssetType::kMesh) {
    if (!bounds_) {
      const StatusOr<std::string> cooked = project.assets().Load(asset.id);
      const StatusOr<Mesh> mesh =
          cooked.ok() ? DecodeMesh(*cooked) : cooked.status();
      bounds_.emplace();
      if (mesh.ok()) {
        for (const Submesh& submesh : mesh->submeshes) {
          bounds_->Include(submesh.bounds);
        }
      }
    }
    if (bounds_->IsEmpty()) return;  // It has a mistake.
    RenderScene scene;
    const float radius = std::max(glm::length(bounds_->Extents()), 0.001f);
    scene.camera = CameraOf(bounds_->Center(), radius * 2.2f);
    scene.objects.push_back({.mesh = asset.id});
    scene.directional_lights.push_back(
        {.direction = glm::normalize(Vec3(-0.3f, -1, -0.5f)),
         .illuminance = Vec3(3),
         .cast_shadows = false});
    ImGui::Image(view(std::move(scene)), ImVec2(size, size));
  } else {
    return;
  }
  ImGui::SameLine();
}

void AssetPanel::DrawFile(UiContext& context, const AssetInfo& asset) {
  if (asset.type == AssetType::kMesh || asset.type == AssetType::kPrefab) {
    if (ImGui::Button("Add to scene")) {
      AddToScene(context, asset, std::nullopt);
    }
    ImGui::SameLine();
  }
  if (ImGui::Button("Delete file")) {
    // Fails if something uses it, and says what. It goes to the trash.
    context.commands.Post("asset.delete", {{"asset", asset.id.ToString()}});
  }
  // Without the part, for one of several in a file.
  const std::string file = asset.path.substr(0, asset.path.find('#'));
  if (path_.empty() || !ImGui::IsAnyItemActive()) path_ = file;
  if (ImGui::InputText("Path", &path_, ImGuiInputTextFlags_EnterReturnsTrue) &&
      path_ != file && !path_.empty()) {
    context.commands.Post("asset.move",
                          {{"asset", asset.id.ToString()}, {"path", path_}});
  }
}

void AssetPanel::DrawFields(UiContext& context, const Project& project,
                            const AssetSource& source) {
  const MadeFileKind* const kind = FindMadeFileKind(source.path);
  const StructInfo* const type =
      kind ? kind->type(context.editor.commands().types())
           : source.settings_type;
  if (!type || type->fields.empty()) return;
  // Someone else may have changed the file.
  constexpr double kReadSeconds = 0.5;
  const double now = ImGui::GetTime();
  if (fields_.is_null() || (edited_ == fields_ && !ImGui::IsAnyItemActive() &&
                            now - read_time_ > kReadSeconds)) {
    Json stored = source.settings;
    if (kind) {
      const StatusOr<std::string> text = project.files().ReadFile(source.path);
      StatusOr<Json> json = text.ok() ? ParseJson(*text) : text.status();
      if (!json.ok()) return;
      stored = *std::move(json);
    }
    fields_ = WithDefaults(*type, stored);
    edited_ = fields_;
    read_time_ = now;
  }
  bool applies = false;
  if (kind) {
    ImGui::TextDisabled("Made in the editor");
    applies = !ImGui::IsAnyItemActive();
  } else {
    // Importing can take long, so that has a button.
    ImGui::BeginDisabled(edited_ == fields_);
    applies = ImGui::Button("Apply");
    ImGui::SameLine();
    if (ImGui::Button("Revert")) edited_ = fields_;
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("Import settings");
  }
  const ValueEditor::Targets targets = {.assets = &project.assets()};
  for (const FieldInfo& field : type->fields) {
    values_.Edit(field, targets, source.id.ToString() + "/" + field.name,
                 edited_[field.name]);
  }
  if (applies) PostChanges(context, source.id, kind);
}

void AssetPanel::PostChanges(UiContext& context, const AssetId& source,
                             const MadeFileKind* kind) {
  if (edited_ == fields_) return;
  Json changes = Json::object();
  for (const auto& [name, value] : edited_.items()) {
    if (value != fields_[name]) changes[name] = value;
  }
  context.commands.Post(
      std::string(kind ? kind->set : "asset.set_import_settings"),
      {{"asset", source.ToString()},
       {kind ? "fields" : "settings", std::move(changes)}});
  // Read again what is true after that. If it fails, those are the old values.
  fields_ = nullptr;
  edited_ = nullptr;
  bounds_.reset();
}

}  // namespace moengine
