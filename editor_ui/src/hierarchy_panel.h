// The entities of the scene as a tree.

#ifndef MOENGINE_EDITOR_UI_SRC_HIERARCHY_PANEL_H_
#define MOENGINE_EDITOR_UI_SRC_HIERARCHY_PANEL_H_

#include <string>
#include <unordered_set>
#include <vector>

#include "moengine/scene/scene.h"
#include "ui_context.h"

namespace moengine {

class HierarchyPanel {
 public:
  void Draw(UiContext& context);

 private:
  struct Row {
    Entity entity = kNullEntity;
    int depth = 0;
  };

  // Those that can be seen, in order.
  std::vector<Row> FindRows(const Scene& scene) const;
  void DrawRow(UiContext& context, const Scene& scene, const Row& row);
  void HandleClick(UiContext& context, const Scene& scene, const EntityId& id);
  void AcceptDrop(UiContext& context, const Scene& scene, Entity target);
  void Create(UiContext& context, const EntityId& parent);

  std::string search_;
  std::unordered_set<EntityId> open_;
  std::vector<Row> rows_;  // Of this frame.
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_HIERARCHY_PANEL_H_
