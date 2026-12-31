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
