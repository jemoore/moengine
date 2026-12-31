#include "inspector_panel.h"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <utility>

#include "moengine/core/json.h"
#include "moengine/editor/project.h"
#include "moengine/reflect/fields.h"
#include "moengine/scene/components.h"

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

}  // namespace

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
  for (const FieldInfo& field : type.fields) {
    Json value = (*fields)[field.name];
    if (!values_.Edit(field, targets, path + field.name, value)) continue;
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
  DrawAddButton(context, scene, entities);
  ImGui::End();
}

}  // namespace moengine
