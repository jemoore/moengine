#include "hierarchy_panel.h"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <ranges>
#include <utility>

#include "moengine/core/json.h"
#include "moengine/scene/components.h"
#include "value_editor.h"

namespace moengine {
namespace {

// Whether the button went down and up on the last item without a drag. ImGui
// does not count clicks on tree nodes while a modifier is held.
bool WasItemClicked() {
  const ImGuiIO& io = ImGui::GetIO();
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  const ImVec2 start = io.MouseClickedPos[ImGuiMouseButton_Left];
  return ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
         ImGui::IsItemHovered() && start.x >= min.x && start.x < max.x &&
         start.y >= min.y && start.y < max.y &&
         io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] <
             io.MouseDragThreshold * io.MouseDragThreshold;
}

}  // namespace

std::vector<HierarchyPanel::Row> HierarchyPanel::FindRows(
    const Scene& scene) const {
  std::vector<Row> rows;
  if (!search_.empty()) {
    for (const Entity entity : scene.InOrder()) {
      if (ContainsIgnoringCase(scene.TryGet<Name>(entity)->name, search_)) {
        rows.push_back({.entity = entity, .depth = 0});
      }
    }
    return rows;
  }
  std::vector<Row> waiting;
  const auto add = [&](std::span<const Entity> entities, int depth) {
    for (const Entity entity : std::views::reverse(entities)) {
      waiting.push_back({.entity = entity, .depth = depth});
    }
  };
  add(scene.Roots(), 0);
  while (!waiting.empty()) {
    const Row row = waiting.back();
    waiting.pop_back();
    rows.push_back(row);
    if (open_.contains(scene.Id(row.entity))) {
      add(scene.Children(row.entity), row.depth + 1);
    }
  }
  return rows;
}

void HierarchyPanel::Create(UiContext& context, const EntityId& parent) {
  Json parameters = {{"name", "Entity"}};
  if (!parent.is_nil()) {
    parameters["parent"] = parent.ToString();
    open_.insert(parent);
  }
  context.commands.Post(
      "entity.create", std::move(parameters),
      [&selection = context.selection](const Json& result) {
        const auto id = EntityId::Parse(result["entity"].get<std::string>());
        if (id.ok()) selection.Set(*id);
      });
}

void HierarchyPanel::HandleClick(UiContext& context, const Scene& scene,
                                 const EntityId& id) {
  const ImGuiIO& io = ImGui::GetIO();
  if (io.KeyCtrl) {
    context.selection.Toggle(id);
    return;
  }
  if (!io.KeyShift || context.selection.ids().empty()) {
    context.selection.Set(id);
    return;
  }
  // From the last selected one to this one.
  const auto row_of = [&](const EntityId& wanted) {
    return std::ranges::find_if(
        rows_, [&](const Row& row) { return scene.Id(row.entity) == wanted; });
  };
  auto from = row_of(context.selection.ids().back());
  auto to = row_of(id);
  if (from == rows_.end() || to == rows_.end()) {
    context.selection.Set(id);
    return;
  }
  const EntityId last = context.selection.ids().back();
  if (to < from) std::swap(from, to);
  std::vector<EntityId> ids;
  for (const Row& row : std::ranges::subrange(from, std::next(to))) {
    const EntityId between = scene.Id(row.entity);
    if (between != last) ids.push_back(between);
  }
  ids.push_back(last);  // Where the next range starts, too.
  context.selection.SetAll(std::move(ids));
}

void HierarchyPanel::AcceptDrop(UiContext& context, const Scene& scene,
                                Entity target) {
  if (!ImGui::BeginDragDropTarget()) return;
  if (const ImGuiPayload* const payload =
          ImGui::AcceptDragDropPayload(kEntityPayload)) {
    const std::string dropped(static_cast<const char*>(payload->Data),
                              static_cast<size_t>(payload->DataSize));
    // All that is selected moves together.
    std::vector<EntityId> moved;
    if (const auto id = EntityId::Parse(dropped); id.ok()) {
      moved = context.selection.Contains(*id)
                  ? WithoutDescendants(scene, context.selection.ids())
                  : std::vector<EntityId>{*id};
    }
    Json commands = Json::array();
    for (const EntityId& id : moved) {
      Json parameters = {{"entity", id.ToString()}, {"parent", nullptr}};
      if (target != kNullEntity) {
        parameters["parent"] = scene.Id(target).ToString();
      }
      commands.push_back(
          {{"command", "entity.reparent"}, {"params", std::move(parameters)}});
    }
    if (!commands.empty()) {
      if (target != kNullEntity) open_.insert(scene.Id(target));
      context.commands.Post("edit.batch", {{"commands", std::move(commands)}});
    }
  }
  ImGui::EndDragDropTarget();
}

void HierarchyPanel::DrawRow(UiContext& context, const Scene& scene,
                             const Row& row) {
  const EntityId id = scene.Id(row.entity);
  const std::string id_text = id.ToString();
  const std::string& name = scene.TryGet<Name>(row.entity)->name;
  const bool has_children =
      search_.empty() && !scene.Children(row.entity).empty();
  ImGui::PushID(id_text.c_str());
  const float indent =
      static_cast<float>(row.depth) * ImGui::GetStyle().IndentSpacing;
  if (indent > 0) ImGui::Indent(indent);

  ImGuiTreeNodeFlags flags =
      ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
      ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_NoTreePushOnOpen;
  if (!has_children) flags |= ImGuiTreeNodeFlags_Leaf;
  if (context.selection.Contains(id)) flags |= ImGuiTreeNodeFlags_Selected;
  const bool is_instance = scene.TryGetInstance(row.entity) != nullptr;
  if (is_instance) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.5f, 0.75f, 1, 1));
  }
  ImGui::SetNextItemOpen(open_.contains(id));
  const bool is_open = ImGui::TreeNodeEx(
      "##entity", flags, "%s", name.empty() ? "(no name)" : name.c_str());
  if (is_instance) {
    ImGui::PopStyleColor();
    ImGui::SetItemTooltip("Instance of a prefab");
  }
  if (has_children && ImGui::IsItemToggledOpen()) {
    if (is_open) {
      open_.insert(id);
    } else {
      open_.erase(id);
    }
  } else if (WasItemClicked()) {
    // On release, so that dragging does not change the selection.
    HandleClick(context, scene, id);
  }
  if (ImGui::BeginDragDropSource()) {
    ImGui::SetDragDropPayload(kEntityPayload, id_text.data(), id_text.size());
    ImGui::TextUnformatted(name.c_str());
    ImGui::EndDragDropSource();
  }
  AcceptDrop(context, scene, row.entity);
  if (ImGui::BeginPopupContextItem("menu")) {
    if (ImGui::IsWindowAppearing() && !context.selection.Contains(id)) {
      context.selection.Set(id);
    }
    if (ImGui::MenuItem("Create child")) Create(context, id);
    if (ImGui::MenuItem("Duplicate")) DuplicateSelected(context);
    if (ImGui::MenuItem("Delete")) DeleteSelected(context);
    ImGui::EndPopup();
  }

  if (indent > 0) ImGui::Unindent(indent);
  ImGui::PopID();
}

void HierarchyPanel::Draw(UiContext& context) {
  if (!ImGui::Begin("Hierarchy")) {
    ImGui::End();
    return;
  }
  const EditorSession* const session = context.editor.session();
  if (!session) {
    ImGui::TextDisabled("No project is open.");
    ImGui::End();
    return;
  }
  const Scene& scene = session->scene();
  if (ImGui::Button("Create")) Create(context, EntityId());
  ImGui::SetItemTooltip("Adds an entity to the scene");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(-FLT_MIN);
  ImGui::InputTextWithHint("##search", "Search", &search_);

  if (ImGui::BeginChild("entities")) {
    rows_ = FindRows(scene);
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(rows_.size()));
    while (clipper.Step()) {
      for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
        DrawRow(context, scene, rows_[static_cast<size_t>(i)]);
      }
    }
    // The space below is for making something a root, and for selecting
    // nothing.
    const ImVec2 space = ImGui::GetContentRegionAvail();
    ImGui::InvisibleButton(
        "space", ImVec2(std::max(space.x, 1.0f), std::max(space.y, 20.0f)));
    if (ImGui::IsItemClicked()) context.selection.Clear();
    AcceptDrop(context, scene, kNullEntity);
  }
  ImGui::EndChild();
  ImGui::End();
}

}  // namespace moengine
