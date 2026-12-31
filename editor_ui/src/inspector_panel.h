// The components of what is selected.

#ifndef MOENGINE_EDITOR_UI_SRC_INSPECTOR_PANEL_H_
#define MOENGINE_EDITOR_UI_SRC_INSPECTOR_PANEL_H_

#include <string>
#include <vector>

#include "moengine/reflect/type_info.h"
#include "moengine/scene/scene.h"
#include "ui_context.h"
#include "value_editor.h"

namespace moengine {

// Shows the entity that was selected last. Changes apply to every selected
// entity that has the component.
class InspectorPanel {
 public:
  void Draw(UiContext& context);

 private:
  // About the prefab that the shown entity comes from, if any.
  static void DrawPrefab(UiContext& context, const Scene& scene, Entity entity);
  // A mark next to the last field, which differs from the prefab. A click on it
  // reverts the field in all entities.
  static void DrawRevert(UiContext& context, const Scene& scene,
                         const std::vector<Entity>& entities,
                         const StructInfo& type, const std::string& field);
  // What the instance has removed.
  static void DrawRemoved(UiContext& context, const Scene& scene,
                          Entity entity);
  void DrawComponent(UiContext& context, const Scene& scene,
                     const std::vector<Entity>& entities,
                     const StructInfo& type);
  void DrawAddButton(UiContext& context, const Scene& scene,
                     const std::vector<Entity>& entities);

  ValueEditor values_;
  std::string search_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_INSPECTOR_PANEL_H_
