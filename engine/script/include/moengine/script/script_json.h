// Values of scripts as JSON.

#ifndef MOENGINE_SCRIPT_SCRIPT_JSON_H_
#define MOENGINE_SCRIPT_SCRIPT_JSON_H_

#include "moengine/core/json.h"
#include "moengine/core/status.h"
#include "moengine/scene/scene.h"
#include "moengine/script/script_value.h"

namespace moengine {

// Only for nil, booleans, numbers, strings, and lists and tables of them, which
// come back as they were. Fails for others.
StatusOr<Json> JsonFromScript(const ScriptValue& value);
ScriptValue ScriptFromJson(const Json& json);

// For people and agents: also has a form for everything else. Vectors become
// lists, entities {"entity": "<id>", "name": "..."}, components their fields,
// and numbers that JSON does not have a text.
Json DescribeScriptValue(const ScriptValue& value, const Scene& scene);

}  // namespace moengine

#endif  // MOENGINE_SCRIPT_SCRIPT_JSON_H_
