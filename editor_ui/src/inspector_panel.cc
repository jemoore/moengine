#include "inspector_panel.h"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <utility>

#include "moengine/core/json.h"
#include "moengine/editor/project.h"
#include "moengine/reflect/fields.h"
#include "moengine/scene/components.h"
#include "moengine/scene/prefab.h"

namespace moengine {
namespace {

// One command for each entity that `applies` to, as one step of the history.
template <typename Applies>
Json Batch(const Scene& scene, const std::vector<Entity>& entities,
           const std::string& command, const Json& parameters,
           const Applies& applies) {
  Json commands = Json::array();
  for (const Entity entity : entities) {
    if (!applies(entity)) continue;
    Json own = parameters;
    own["entity"] = scene.Id(entity).ToString();
    commands.push_back({{"command", command}, {"params", std::move(own)}});
  }
  return {{"commands", std::move(commands)}};
}

// Every entity has these.
bool IsRequired(const StructInfo& type) {
  return type.name == "Name" || type.name == "Transform";
}

// Every instance has these of its own, so they are no changes.
bool IsOwn(const Scene& scene, Entity entity, const StructInfo& type,
           const std::string& field) {
  return scene.TryGetInstance(entity) &&
         ((type.name == "Name" && field == "name") ||
          (type.name == "Transform" &&
           (field == "position" || field == "rotation")));
}

float MarkWidth() { return ImGui::GetFontSize() * 0.6f; }

}  // namespace

void InspectorPanel::DrawPrefab(UiContext& context, const Scene& scene,
                                Entity entity) {
  const PrefabMember* const member = scene.TryGetMember(entity);
  if (!member) return;
  const PrefabInstance& instance = *scene.TryGetInstance(member->root);
  const std::string root = scene.Id(member->root).ToString();
  ImGui::TextDisabled(
      "%s%s", instance.prefab ? "" : "Missing: ", instance.asset.path.c_str());
  const auto post = [&](const char* command) {
    context.commands.Post(command, {{"entity", root}});
  };
  ImGui::BeginDisabled(!instance.prefab);
  if (ImGui::Button("Apply all")) post("prefab.apply_overrides");
  ImGui::SetItemTooltip("Changes the prefab to be like this instance.");
  ImGui::SameLine();
  if (ImGui::Button("Revert all")) post("prefab.revert_overrides");
  ImGui::SetItemTooltip("Makes this instance like the prefab again.");
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Unpack")) post("prefab.unpack");
  ImGui::SetItemTooltip("It no longer follows the prefab.");
}

void InspectorPanel::DrawRevert(UiContext& context, const Scene& scene,
                                const std::vector<Entity>& entities,
                                const StructInfo& type,
                                const std::string& field) {
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  const ImVec2 next = ImGui::GetCursorScreenPos();
  const float width = MarkWidth();
  ImGui::SetCursorScreenPos(ImVec2(min.x - width, min.y));
  const bool is_clicked =
      ImGui::InvisibleButton(("Revert " + field).c_str(),
                             ImVec2(width, std::max(max.y - min.y, 1.0f)));
  ImGui::SetItemTooltip("Differs from the prefab. Click to revert.");
  ImGui::GetWindowDrawList()->AddRectFilled(
      ImVec2(min.x - width, min.y), ImVec2(min.x - width * 0.5f, max.y),
      ImGui::GetColorU32(ImGui::IsItemHovered() ? ImGuiCol_ButtonHovered
                                                : ImGuiCol_CheckMark));
  ImGui::SetCursorScreenPos(next);
  if (!is_clicked) return;
  const bool is_name = type.name == "Name";
  Json commands = Json::array();
  for (const Entity entity : entities) {
    if (!scene.HasComponent(entity, type)) continue;
    if (IsOwn(scene, entity, type, field)) continue;
    const StatusOr<Json> before = FieldsInPrefab(scene, entity, type);
    if (!before.ok()) continue;
    const Json fields = {{field, (*before)[field]}};
    Json parameters =
        is_name ? fields : Json({{"component", type.name}, {"fields", fields}});
    parameters["entity"] = scene.Id(entity).ToString();
    commands.push_back(
        {{"command", is_name ? "entity.update" : "component.set"},
         {"params", std::move(parameters)}});
  }
  context.commands.Post("edit.batch", {{"commands", std::move(commands)}});
}

void InspectorPanel::DrawRemoved(UiContext& context, const Scene& scene,
                                 Entity entity) {
  if (!scene.TryGetMember(entity)) return;
  for (const auto& [name, type] : scene.components().types().components()) {
    if (scene.HasComponent(entity, *type)) continue;
    const StatusOr<Json> fields = FieldsInPrefab(scene, entity, *type);
    if (!fields.ok()) continue;
    if (ImGui::Button(("Restore " + name).c_str())) {
      context.commands.Post("component.add",
                            {{"entity", scene.Id(entity).ToString()},
                             {"component", name},
                             {"fields", *fields}});
    }
    ImGui::SetItemTooltip("The prefab has it, but it was removed here.");
  }
}

void InspectorPanel::DrawComponent(UiContext& context, const Scene& scene,
                                   const std::vector<Entity>& entities,
                                   const StructInfo& type) {
  const Entity shown = entities.back();
  const auto has = [&](Entity entity) {
    return scene.HasComponent(entity, type);
  };
  bool is_kept = true;
  const bool is_open = ImGui::CollapsingHeader(
      type.name.c_str(), IsRequired(type) ? nullptr : &is_kept,
      ImGuiTreeNodeFlags_DefaultOpen);
  if (!type.doc.empty()) ImGui::SetItemTooltip("%s", type.doc.c_str());
  if (!is_kept) {
    context.commands.Post("edit.batch",
                          Batch(scene, entities, "component.remove",
                                {{"component", type.name}}, has));
    return;
  }
  if (!is_open) return;
  const StatusOr<Json> fields = scene.GetComponent(shown, type);
  if (!fields.ok()) {
    ImGui::TextWrapped("%s", fields.status().message().c_str());
    return;
  }
  const Project* const project = context.editor.project();
  const ValueEditor::Targets targets = {
      .scene = &scene, .assets = project ? &project->assets() : nullptr};
  const std::string path = scene.Id(shown).ToString() + "/" + type.name + "/";
  const bool is_copy = scene.TryGetMember(shown) != nullptr;
  const StatusOr<Json> before = FieldsInPrefab(scene, shown, type);
  if (is_copy && !before.ok()) ImGui::TextDisabled("Not in the prefab.");
  // Room for the marks.
  if (is_copy) ImGui::Indent(MarkWidth());
  for (const FieldInfo& field : type.fields) {
    Json value = (*fields)[field.name];
    ImGui::BeginGroup();
    const bool is_edited =
        values_.Edit(field, targets, path + field.name, value);
    ImGui::EndGroup();
    if (before.ok() && (*before)[field.name] != (*fields)[field.name] &&
        !IsOwn(scene, shown, type, field.name)) {
      DrawRevert(context, scene, entities, type, field.name);
    }
    if (!is_edited) continue;
    // Names and tags have a command of their own.
    const bool is_name = type.name == "Name";
    Json parameters = {{field.name, std::move(value)}};
    if (!is_name) {
      parameters = {{"component", type.name},
                    {"fields", std::move(parameters)}};
    }
    context.commands.PostLive(
        path + field.name, "edit.batch",
        Batch(scene, entities, is_name ? "entity.update" : "component.set",
              parameters, has));
  }
  if (is_copy) ImGui::Unindent(MarkWidth());
}

void InspectorPanel::DrawAddButton(UiContext& context, const Scene& scene,
                                   const std::vector<Entity>& entities) {
  ImGui::Spacing();
  if (ImGui::Button("Add component", ImVec2(-FLT_MIN, 0))) {
    ImGui::OpenPopup("add");
  }
  if (!ImGui::BeginPopup("add")) return;
  if (ImGui::IsWindowAppearing()) {
    search_.clear();
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::InputTextWithHint("##search", "Search", &search_);
  for (const auto& [name, info] : scene.components().types().components()) {
    const StructInfo& type = *info;
    if (scene.HasComponent(entities.back(), type) ||
        !ContainsIgnoringCase(name, search_)) {
      continue;
    }
    if (ImGui::Selectable(name.c_str())) {
      context.commands.Post("edit.batch",
                            Batch(scene, entities, "component.add",
                                  {{"component", name}}, [&](Entity entity) {
                                    return !scene.HasComponent(entity, type);
                                  }));
    }
    if (!type.doc.empty()) ImGui::SetItemTooltip("%s", type.doc.c_str());
  }
  ImGui::EndPopup();
}

void InspectorPanel::Draw(UiContext& context) {
  if (!ImGui::Begin("Inspector")) {
    ImGui::End();
    return;
  }
  const EditorSession* const session = context.editor.session();
  std::vector<Entity> entities;
  if (session) {
    for (const EntityId& id : context.selection.ids()) {
      const StatusOr<Entity> entity = session->scene().FindById(id);
      if (entity.ok()) entities.push_back(*entity);
    }
  }
  if (!session || entities.empty()) {
    ImGui::TextDisabled("Nothing is selected.");
    ImGui::End();
    return;
  }
  const Scene& scene = session->scene();
  if (entities.size() > 1) {
    ImGui::TextDisabled("%zu entities. Changes apply to all of them.",
                        entities.size());
  }
  ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
  DrawPrefab(context, scene, entities.back());
  // First what every entity has.
  const auto& components = scene.components().types().components();
  for (const bool required : {true, false}) {
    for (const auto& [name, type] : components) {
      if (IsRequired(*type) == required &&
          scene.HasComponent(entities.back(), *type)) {
        ImGui::PushID(name.c_str());
        DrawComponent(context, scene, entities, *type);
        ImGui::PopID();
      }
    }
  }
  for (const auto& [name, component] : scene.Unknown(entities.back())) {
    ImGui::TextDisabled("%s is unknown, and stays as it is.", name.c_str());
  }
  ImGui::PopItemWidth();
  DrawRemoved(context, scene, entities.back());
  DrawAddButton(context, scene, entities);
  ImGui::End();
}

}  // namespace moengine
