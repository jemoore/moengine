// Widgets for values of every type that components can have.

#ifndef MOENGINE_EDITOR_UI_SRC_VALUE_EDITOR_H_
#define MOENGINE_EDITOR_UI_SRC_VALUE_EDITOR_H_

#include <map>
#include <string>

#include "moengine/core/json.h"
#include "moengine/core/math.h"
#include "moengine/editor/asset_pipeline.h"
#include "moengine/reflect/type_info.h"
#include "moengine/scene/scene.h"

namespace moengine {

// An ImGui drag and drop payload with the text of an EntityId.
inline constexpr const char* kEntityPayload = "entity";

class ValueEditor {
 public:
  // What references can point to. `assets` may be null.
  struct Targets {
    const Scene* scene = nullptr;
    const AssetPipeline* assets = nullptr;
  };

  // Shows a field with its name, and returns whether the user changed `value`,
  // which has the form of fields.h. `path` is unique among all that are shown.
  bool Edit(const FieldInfo& field, const Targets& targets,
            const std::string& path, Json& value);

 private:
  struct Place {
    const FieldInfo& field;
    const Targets& targets;
    std::string path;
  };

  bool EditValue(const Place& place, const TypeInfo& type, const char* label,
                 Json& value);
  bool EditRotation(const Place& place, const char* label, Json& value);
  bool EditEntity(const Place& place, const char* label, Json& value);
  bool EditAsset(const Place& place, const char* label, Json& value);
  bool EditJson(const Place& place, const char* label, Json& value);
  bool EditList(const Place& place, const TypeInfo& type, const char* label,
                Json& value);
  bool EditOptional(const Place& place, const TypeInfo& type, const char* label,
                    Json& value);
  bool EditStruct(const Place& place, const TypeInfo& type, const char* label,
                  Json& value);

  // Many angles mean the same rotation. These are the ones that the user
  // chose, by path, so that a drag does not jump to others.
  std::map<std::string, Vec3> angles_;
  // Text that is not valid JSON yet, by path.
  std::map<std::string, std::string> json_texts_;
  std::string search_;
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_VALUE_EDITOR_H_
