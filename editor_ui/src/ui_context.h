// What all panels share.

#ifndef MOENGINE_EDITOR_UI_SRC_UI_CONTEXT_H_
#define MOENGINE_EDITOR_UI_SRC_UI_CONTEXT_H_

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "moengine/core/math.h"
#include "moengine/core/uuid.h"
#include "moengine/editor/asset_pipeline.h"
#include "moengine/editor/editor.h"
#include "moengine/scene/scene.h"
#include "ui_commands.h"

namespace moengine {

// The selected entities. Belongs to this window: agents name what they mean.
class Selection {
 public:
  // The one selected last is what the inspector shows.
  std::span<const EntityId> ids() const { return ids_; }
  bool Contains(const EntityId& id) const;

  void Clear() { ids_.clear(); }
  void Set(const EntityId& id) { ids_.assign(1, id); }
  void SetAll(std::vector<EntityId> ids) { ids_ = std::move(ids); }
  // Adds it, or removes it if it is there.
  void Toggle(const EntityId& id);
  // Forgets what `scene` does not have.
  void Prune(const Scene& scene);

 private:
  std::vector<EntityId> ids_;
};

struct UiContext {
  const Editor& editor;
  UiCommands& commands;
  Selection& selection;
};

// Commands for everything that is selected, as one undo step.
void DeleteSelected(UiContext& context);
void DuplicateSelected(UiContext& context);

// Without those that are below another one of them, which commands for
// everything below an entity cover already.
std::vector<EntityId> WithoutDescendants(const Scene& scene,
                                         std::span<const EntityId> ids);

// Whether `text` contains `part`, whatever the case of ASCII letters.
bool ContainsIgnoringCase(std::string_view text, std::string_view part);

// An ImGui drag and drop payload with the text of an AssetId.
inline constexpr const char* kAssetPayload = "asset";
// The asset that is dropped on the last item now. Null if there is none or if
// `accepts` does not want it.
const AssetInfo* DroppedAsset(
    const AssetPipeline* assets,
    const std::function<bool(const AssetInfo& asset)>& accepts);
// Creates an entity with a mesh or a prefab and selects it. Does nothing for
// other assets. Without a position, it is where the prefab says or at 0.
void AddToScene(UiContext& context, const AssetInfo& asset,
                const std::optional<Vec3>& position);

// Such as "directional_light" as "Directional light".
std::string Readable(std::string_view name);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_UI_CONTEXT_H_
