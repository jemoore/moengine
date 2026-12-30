#include "ui_context.h"

#include <imgui.h>

#include <algorithm>
#include <utility>

#include "moengine/core/json.h"

namespace moengine {
namespace {

char Lower(char c) {
  return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

// `name` for each selected entity, as one step.
void PostForSelected(UiContext& context, const std::string& name,
                     UiCommands::Done done) {
  const EditorSession* const session = context.editor.session();
  if (!session) return;
  Json commands = Json::array();
  for (const EntityId& id :
       WithoutDescendants(session->scene(), context.selection.ids())) {
    commands.push_back(
        {{"command", name}, {"params", {{"entity", id.ToString()}}}});
  }
  if (commands.empty()) return;
  context.commands.Post("edit.batch", {{"commands", std::move(commands)}},
                        std::move(done));
}

}  // namespace

bool Selection::Contains(const EntityId& id) const {
  return std::ranges::find(ids_, id) != ids_.end();
}

void Selection::Toggle(const EntityId& id) {
  if (std::erase(ids_, id) == 0) ids_.push_back(id);
}

void Selection::Prune(const Scene& scene) {
  std::erase_if(ids_,
                [&](const EntityId& id) { return !scene.FindById(id).ok(); });
}

const AssetInfo* DroppedAsset(
    const AssetPipeline* assets,
    const std::function<bool(const AssetInfo& asset)>& accepts) {
  if (!assets || !ImGui::BeginDragDropTarget()) return nullptr;
  const AssetInfo* result = nullptr;
  if (const ImGuiPayload* const payload = ImGui::GetDragDropPayload();
      payload && payload->IsDataType(kAssetPayload)) {
    const StatusOr<AssetId> id =
        AssetId::Parse(std::string(static_cast<const char*>(payload->Data),
                                   static_cast<size_t>(payload->DataSize)));
    const AssetInfo* const asset = id.ok() ? assets->Find(*id) : nullptr;
    // Asking for it shows that it can be dropped here.
    if (asset && accepts(*asset) &&
        ImGui::AcceptDragDropPayload(kAssetPayload)) {
      result = asset;
    }
  }
  ImGui::EndDragDropTarget();
  return result;
}

void AddToScene(UiContext& context, const AssetInfo& asset,
                const std::optional<Vec3>& position) {
  Json components = Json::object();
  if (position) {
    components["Transform"] = {
        {"position", {position->x, position->y, position->z}}};
  }
  const auto select = [&selection = context.selection](const Json& result) {
    const auto id = EntityId::Parse(result["entity"].get<std::string>());
    if (id.ok()) selection.Set(*id);
  };
  if (asset.type == AssetType::kPrefab) {
    context.commands.Post(
        "prefab.instantiate",
        {{"prefab", asset.id.ToString()}, {"components", components}}, select);
  } else if (asset.type == AssetType::kMesh) {
    components["MeshRenderer"] = {
        {"mesh", {{"id", asset.id.ToString()}, {"path", asset.path}}}};
    // Such as "Crate" for models/crate.glb#mesh/Crate.
    const std::string name =
        asset.path.substr(asset.path.find_last_of('/') + 1);
    context.commands.Post("entity.create",
                          {{"name", name}, {"components", components}}, select);
  }
}

void DeleteSelected(UiContext& context) {
  PostForSelected(context, "entity.delete", {});
}

void DuplicateSelected(UiContext& context) {
  PostForSelected(context, "entity.duplicate",
                  [&selection = context.selection](const Json& result) {
                    std::vector<EntityId> copies;
                    for (const Json& copy : result["results"]) {
                      const auto id =
                          EntityId::Parse(copy["entity"].get<std::string>());
                      if (id.ok()) copies.push_back(*id);
                    }
                    selection.SetAll(std::move(copies));
                  });
}

std::vector<EntityId> WithoutDescendants(const Scene& scene,
                                         std::span<const EntityId> ids) {
  std::vector<EntityId> result;
  for (const EntityId& id : ids) {
    const StatusOr<Entity> entity = scene.FindById(id);
    if (!entity.ok()) continue;
    bool is_below = false;
    for (Entity above = scene.Parent(*entity);
         above != kNullEntity && !is_below; above = scene.Parent(above)) {
      is_below = std::ranges::find(ids, scene.Id(above)) != ids.end();
    }
    if (!is_below) result.push_back(id);
  }
  return result;
}

bool ContainsIgnoringCase(std::string_view text, std::string_view part) {
  return !std::ranges::search(text, part, {}, Lower, Lower).empty() ||
         part.empty();
}

std::string Readable(std::string_view name) {
  std::string result(name);
  std::ranges::replace(result, '_', ' ');
  if (!result.empty() && result[0] >= 'a' && result[0] <= 'z') {
    result[0] = static_cast<char>(result[0] - 'a' + 'A');
  }
  return result;
}

}  // namespace moengine
