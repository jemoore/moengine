// The component that gives behavior to entities.

#ifndef MOENGINE_SCRIPT_SCRIPT_COMPONENT_H_
#define MOENGINE_SCRIPT_SCRIPT_COMPONENT_H_

#include <vector>

#include "moengine/core/json.h"
#include "moengine/reflect/references.h"
#include "moengine/scene/component_registry.h"

namespace moengine {

struct ScriptEntry {
  AssetRef script;
  // An object with values for the properties that the script declares. The
  // others have their default. Entities are written as {"entity": "<id>"}, and
  // assets as {"asset": {"id": "<id>", "path": "..."}}.
  Json properties = Json::object();

  friend bool operator==(const ScriptEntry&, const ScriptEntry&) = default;
};

struct Script {
  std::vector<ScriptEntry> scripts;

  friend bool operator==(const Script&, const Script&) = default;
};

void RegisterScriptComponent(ComponentRegistry& components);

}  // namespace moengine

#endif  // MOENGINE_SCRIPT_SCRIPT_COMPONENT_H_
